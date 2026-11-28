#ifdef IPCAM_HOST_TEST
#include "host_shim.h"
#else
#include <os/os.h>
#include <os/mem.h>
#include <components/log.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include <lwip/tcp.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "ipcam.h"

#ifndef IPCAM_HTTP_PORT
#define IPCAM_HTTP_PORT 80
#endif
#define MAX_CLIENTS 3
static beken_mutex_t client_lock;
static unsigned clients;

#include "web_assets.h"

/* send() may write fewer bytes than requested. Never retain a camera buffer here. */
static int send_all(int fd, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size) {
        int n = send(fd, p, size > 4096 ? 4096 : size, 0);
        if (n <= 0) return -1;
        p += n;
        size -= n;
    }
    return 0;
}

static int reply(int fd, const char *status, const char *type, const void *body, size_t size)
{
    char header[256];
    int n = snprintf(header, sizeof(header),
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n", status, type, (unsigned)size);
    if (n < 0 || n >= (int)sizeof(header) || send_all(fd, header, n)) return -1;
    return send_all(fd, body, size);
}

static void send_image(int fd, bool stream)
{
    if (ipcam_config()->codec) {
        reply(fd, "409 Conflict", "text/plain", "Select MJPEG for this endpoint", 30);
        return;
    }
    uint8_t *copy = psram_malloc(IPCAM_FRAME_CAPACITY);
    if (!copy) { reply(fd, "503 Service Unavailable", "text/plain", "No frame memory", 15); return; }
    uint32_t length = 0, sequence = 0;
    unsigned waited = 0;
    bool started = false;
    for (;;) {
        if (!ipcam_copy_frame(copy, &length, &sequence)) {
            if (waited >= 5000) {
                if (!started) reply(fd, "503 Service Unavailable", "text/plain", "No camera frames", 16);
                break;
            }
            rtos_delay_milliseconds(5);
            waited += 5;
            continue;
        }
        waited = 0;
        if (!stream) { reply(fd, "200 OK", "image/jpeg", copy, length); break; }
        if (!started) {
            static const char header[] = "HTTP/1.1 200 OK\r\n"
                "Content-Type: multipart/x-mixed-replace; boundary=bkframe\r\n"
                "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
            if (send_all(fd, header, sizeof(header)-1)) break;
            started = true;
        }
        char part[128];
        int n = snprintf(part, sizeof(part), "--bkframe\r\nContent-Type: image/jpeg\r\n"
                         "Content-Length: %u\r\n\r\n", (unsigned)length);
        if (n < 0 || n >= (int)sizeof(part) || send_all(fd, part, n) ||
            send_all(fd, copy, length) || send_all(fd, "\r\n", 2)) break;
    }
    psram_free(copy);
}

static void send_h264(int fd, bool framed)
{
    if (!ipcam_config()->codec) {
        static const char error[] = "Select H.264 in camera settings first";
        reply(fd, "409 Conflict", "text/plain", error, sizeof(error)-1);
        return;
    }
    /* Bound TCP stalls; UDP/RTP is the preferred FPV transport. */
    struct timeval timeout = {.tv_sec = 0, .tv_usec = 200000};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    uint8_t *copy = psram_malloc(IPCAM_H264_CAPACITY);
    if (!copy) { reply(fd, "503 Service Unavailable", "text/plain", "No frame memory", 15); return; }
    uint32_t length = 0, sequence = 0, timestamp = 0;
    bool key = false, started = false;
    unsigned waited = 0;
    ipcam_request_keyframe();
    for (;;) {
        if (!ipcam_copy_h264(copy, &length, &sequence, &timestamp, &key)) {
            if (waited >= 5000) {
                if (!started) reply(fd, "503 Service Unavailable", "text/plain", "No camera frames", 16);
                break;
            }
            if (waited && waited % 1000 == 0) ipcam_request_keyframe();
            rtos_delay_milliseconds(5);
            waited += 5;
            continue;
        }
        waited = 0;
        if (!started) {
            const char *header = framed ?
                "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" :
                "HTTP/1.1 200 OK\r\nContent-Type: video/h264\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
            if (send_all(fd, header, strlen(header))) break;
            started = true;
        }
        if (framed) {
            /* Big-endian length, MCU capture timestamp in ms, IDR flag. */
            uint32_t header[] = {htonl(length), htonl(timestamp), htonl(key ? 1 : 0)};
            if (send_all(fd, header, sizeof(header))) break;
        }
        if (send_all(fd, copy, length)) break;
    }
    psram_free(copy);
}

static void configure(int fd, const char *query)
{
    if (!query) { reply(fd, "400 Bad Request", "text/plain", "Missing settings", 16); return; }
    char codec[16], extra;
    unsigned fps;
    /* Exact grammar rejects extra parameters and partial numeric values. */
    if (sscanf(query, "codec=%15[^&]&fps=%u%c", codec, &fps, &extra) != 2 ||
        (strcmp(codec, "mjpeg") && strcmp(codec, "h264"))) {
        reply(fd, "400 Bad Request", "text/plain", "Invalid settings", 16); return;
    }
    ipcam_config_t c = ipcam_config_preset(!strcmp(codec, "h264"), fps);
    if (ipcam_config_validate(&c) != BK_OK) {
        reply(fd, "400 Bad Request", "text/plain", "Unsupported frame rate", 22); return;
    }
    if (ipcam_config_save(&c) != BK_OK || ipcam_schedule_reboot() != BK_OK) {
        reply(fd, "503 Service Unavailable", "text/plain", "Could not apply settings", 24); return;
    }
    static const char body[] = "{\"saved\":true,\"restarting\":true}";
    reply(fd, "202 Accepted", "application/json", body, sizeof(body)-1);
}

static void handle_client(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char request[1024], path[128], version[16], method[16];
    size_t used = 0;
    bool complete = false;
    /* Read fragmented HTTP headers; a single recv is not necessarily a request. */
    while (used < sizeof(request)-1) {
        int n = recv(fd, request+used, sizeof(request)-1-used, 0);
        if (n <= 0) break;
        used += n;
        request[used] = 0;
        if (strstr(request, "\r\n\r\n")) { complete = true; break; }
    }
    if (!complete || sscanf(request, "%15s %127s %15s", method, path, version) != 3 ||
        (strcmp(version, "HTTP/1.0") && strcmp(version, "HTTP/1.1"))) {
        reply(fd, "400 Bad Request", "text/plain", "Invalid request", 15);
    } else {
        char *query = strchr(path, '?');
        if (query) *query++ = 0;
        if (!strcmp(path, "/config") && !strcmp(method, "POST")) {
            configure(fd, query);
        } else if (strcmp(method, "GET")) {
            reply(fd, "405 Method Not Allowed", "text/plain", "Use GET or POST /config", 23);
        } else if (!strcmp(path, "/")) {
            reply(fd, "200 OK", "text/html; charset=utf-8", index_html, sizeof(index_html)-1);
        } else if (!strcmp(path, "/player.js")) {
            reply(fd, "200 OK", "application/javascript", player_js, sizeof(player_js)-1);
        } else if (!strcmp(path, "/status") || !strcmp(path, "/config")) {
            uint32_t count, invalid;
            int error;
            char body[640];
            const ipcam_config_t *c = ipcam_config();
            ipcam_rtp_status_t rtp;
            ipcam_rtp_status(&rtp);
            ipcam_camera_status(&count, &invalid, &error);
            int n = snprintf(body, sizeof(body), "{\"frames\":%u,\"invalid\":%u,"
                "\"camera_error\":%d,\"width\":%d,\"height\":%d,"
                "\"codec\":\"%s\",\"target_fps\":%u,\"fps_x10\":%u,"
                "\"mclk_mhz\":%u,\"sensor_pll\":%u,\"live_max_age_ms\":%u,"
                "\"rtsp_url\":\"rtsp://" IPCAM_IP ":554/live\",\"rtp_active\":%u,"
                "\"rtp_frames\":%u,\"rtp_packets\":%u,\"rtp_dropped\":%u,\"rtp_max_send_age_ms\":%u,"
                "\"rtp_send_errors\":%u,\"rtp_age_drops\":%u,\"rtp_last_errno\":%d,"
                "\"rtp_send_retries\":%u,\"rtp_recovered_packets\":%u}",
                (unsigned)count, (unsigned)invalid, error, IPCAM_WIDTH, IPCAM_HEIGHT,
                ipcam_codec_name(), c->fps, ipcam_measured_fps_x10(), c->mclk, c->pll,
                IPCAM_LIVE_MAX_AGE_MS, rtp.active, rtp.frames, rtp.packets, rtp.dropped, rtp.max_age_ms,
                rtp.send_errors, rtp.age_drops, rtp.last_send_errno, rtp.send_retries, rtp.recovered_packets);
            reply(fd, "200 OK", "application/json", body, n);
        } else if (!strcmp(path, "/stream")) send_image(fd, true);
        else if (!strcmp(path, "/snapshot.jpg")) send_image(fd, false);
        else if (!strcmp(path, "/stream.h264")) send_h264(fd, false);
        else if (!strcmp(path, "/stream.avc")) send_h264(fd, true);
        else reply(fd, "404 Not Found", "text/plain", "Not found", 9);
    }
    close(fd);
    rtos_lock_mutex(&client_lock);
    --clients;
    rtos_unlock_mutex(&client_lock);
    rtos_delete_thread(NULL);
}

void ipcam_http_run(void)
{
    if (rtos_init_mutex(&client_lock) != BK_OK) return;
    int server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server < 0) return;
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(IPCAM_HTTP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) || listen(server, MAX_CLIENTS)) {
        BK_LOGE("ipcam", "HTTP bind/listen failed\n"); close(server); return;
    }
    for (;;) {
        int fd = accept(server, NULL, NULL);
        if (fd < 0) { rtos_delay_milliseconds(20); continue; }
        struct timeval timeout = {.tv_sec = 3, .tv_usec = 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        rtos_lock_mutex(&client_lock);
        bool full = clients >= MAX_CLIENTS;
        if (!full) ++clients;
        rtos_unlock_mutex(&client_lock);
        if (full) {
            /* Closing with an unread request can send TCP RST and discard the
             * 503 body. Drain the bounded header before rejecting admission. */
            char discard[1024];
            size_t used = 0;
            while (used < sizeof(discard)-1) {
                int n = recv(fd, discard+used, sizeof(discard)-1-used, 0);
                if (n <= 0) break;
                used += n;
                discard[used] = 0;
                if (strstr(discard, "\r\n\r\n")) break;
            }
            reply(fd, "503 Service Unavailable", "text/plain", "Too many viewers", 16);
            close(fd);
            continue;
        }
        beken_thread_t thread = NULL;
        int rc = rtos_create_thread(&thread, 6, "http_client", handle_client, 5120, (void *)(intptr_t)fd);
        if (rc != BK_OK) {
            close(fd);
            rtos_lock_mutex(&client_lock); --clients; rtos_unlock_mutex(&client_lock);
        }
    }
}
