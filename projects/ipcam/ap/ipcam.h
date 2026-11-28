#pragma once
#include <stdbool.h>
#include <stdint.h>

#define IPCAM_SSID "BK7258-Camera"
#define IPCAM_PASSWORD "camera7258"
#ifndef IPCAM_IP
#define IPCAM_IP "192.168.4.1"
#endif
#define IPCAM_WIDTH 640
#define IPCAM_HEIGHT 480
#define IPCAM_FRAME_CAPACITY (128 * 1024)
#define IPCAM_H264_CAPACITY (64 * 1024)
#define IPCAM_H264_HISTORY 3
#define IPCAM_LIVE_MAX_AGE_MS 120

typedef struct {
    unsigned codec; /* 0=MJPEG, 1=H.264 */
    unsigned fps; /* Requested frame rate; measured rate is reported separately. */
    unsigned mclk, pll, sync;
} ipcam_config_t;

const ipcam_config_t *ipcam_config(void);
int ipcam_config_load(void);
int ipcam_config_save(const ipcam_config_t *config);
int ipcam_config_validate(const ipcam_config_t *config);
ipcam_config_t ipcam_config_preset(unsigned codec, unsigned fps);
int ipcam_schedule_reboot(void);
const char *ipcam_codec_name(void);
unsigned ipcam_measured_fps_x10(void);
bool ipcam_copy_h264(uint8_t *dst, uint32_t *length, uint32_t *sequence,
                     uint32_t *timestamp, bool *keyframe);
void ipcam_request_keyframe(void);
typedef struct {
    unsigned active, frames, packets, octets, dropped, last_age_ms, max_age_ms;
    unsigned send_errors, age_drops, send_retries, recovered_packets;
    int last_send_errno;
} ipcam_rtp_status_t;
void ipcam_rtp_status(ipcam_rtp_status_t *status);
void ipcam_rtsp_run(void);
void ipcam_rtp_probe_command(char *out, int out_size, int argc, char **argv);

/* DVP data/clock pins are fixed by the BK7258 pin multiplexer. */
#define IPCAM_RESET_PIN 23
#define IPCAM_PWDN_PIN 24
#define IPCAM_SDA_PIN 21
#define IPCAM_SCL_PIN 22

int ipcam_camera_start(void);
bool ipcam_copy_frame(uint8_t *dst, uint32_t *length, uint32_t *sequence);
void ipcam_camera_status(uint32_t *frames, uint32_t *invalid, int *error);
void ipcam_http_run(void);
