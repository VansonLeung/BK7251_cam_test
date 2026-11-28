#include <stdio.h>
#include <string.h>
#include <os/os.h>
#include <bk_private/bk_init.h>
#include <components/log.h>
#include <components/netif.h>
#include <modules/wifi.h>
#include <media_service.h>
#include "ipcam.h"

static void rtsp_task(void *arg)
{
    (void)arg;
    ipcam_rtsp_run();
    rtos_delete_thread(NULL);
}

static int start_access_point(void)
{
    netif_ip4_config_t ip = {0};
    wifi_ap_config_t ap = WIFI_DEFAULT_AP_CONFIG();
    strcpy(ip.ip, IPCAM_IP);
    strcpy(ip.mask, "255.255.255.0");
    strcpy(ip.gateway, IPCAM_IP);
    strcpy(ip.dns, IPCAM_IP);
    int rc = bk_netif_set_ip4_config(NETIF_IF_AP, &ip);
    if (rc != BK_OK) return rc;
    strcpy(ap.ssid, IPCAM_SSID);
    strcpy(ap.password, IPCAM_PASSWORD);
    ap.channel = 6;
    ap.security = WIFI_SECURITY_WPA2_AES;
    ap.disable_dns_server = true;
    rc = bk_wifi_ap_set_config(&ap);
    if (rc != BK_OK) return rc;
    return bk_wifi_ap_start();
}

static void ipcam_task(void *arg)
{
    (void)arg;
    int rc = start_access_point();
    if (rc != BK_OK) {
        BK_LOGE("ipcam", "AP startup failed: %d\n", rc);
        rtos_delete_thread(NULL);
        return;
    }
    BK_LOGI("ipcam", "Wi-Fi: %s; browser: http://%s/\n", IPCAM_SSID, IPCAM_IP);
    if (ipcam_config_load() != BK_OK)
        BK_LOGW("ipcam", "Settings storage unavailable; using safe defaults\n");
    rc = ipcam_camera_start();
    if (rc != BK_OK)
        BK_LOGE("ipcam", "GC2145 startup failed: %d; HTTP diagnostics available\n", rc);
    beken_thread_t rtsp = NULL;
    if (rtos_create_thread(&rtsp, 5, "rtsp", rtsp_task, 12288, NULL) != BK_OK)
        BK_LOGE("ipcam", "RTSP task creation failed\n");
    ipcam_http_run();
    rtos_delete_thread(NULL);
}

int main(void)
{
    bk_init();
    media_service_init();
    beken_thread_t thread = NULL;
    int rc = rtos_create_thread(&thread, 5, "ipcam", ipcam_task, 6144, NULL);
    if (rc != BK_OK) BK_LOGE("ipcam", "Task creation failed: %d\n", rc);
    return 0;
}
