/* Synthetic camera backend for testing the real firmware HTTP server on macOS.
 * This verifies HTTP transport, not the sensor, JPEG codec, Wi-Fi or RTOS port. */
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ipcam.h"

static bool no_frames;
static uint32_t sequence_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 60 + t.tv_nsec / 16666667);
}
bool ipcam_copy_frame(uint8_t *dst, uint32_t *length, uint32_t *sequence) {
    uint32_t next = sequence_now();
    if (no_frames || *sequence == next) return false;
    /* Deliberately synthetic: only transport bytes, not a decodable JPEG. */
    memset(dst, 0x42, 16384);
    dst[0] = 0xff; dst[1] = 0xd8; dst[16382] = 0xff; dst[16383] = 0xd9;
    *length = 16384; *sequence = next;
    return true;
}
void ipcam_camera_status(uint32_t *count, uint32_t *invalid, int *error) {
    *count = no_frames ? 0 : sequence_now();
    *invalid = 0; *error = no_frames ? -1 : 0;
}
static ipcam_config_t current = {0,10,15,0x84,3};
const ipcam_config_t *ipcam_config(void) { return &current; }
const char *ipcam_codec_name(void) { return current.codec ? "h264" : "mjpeg"; }
unsigned ipcam_measured_fps_x10(void) { return 200; }
int ipcam_config_save(const ipcam_config_t *c) { (void)c; return 0; }
int ipcam_schedule_reboot(void) { return 0; }
void ipcam_request_keyframe(void) {}
void ipcam_rtp_status(ipcam_rtp_status_t *s) { memset(s,0,sizeof(*s)); }
bool ipcam_copy_h264(uint8_t *dst, uint32_t *length, uint32_t *sequence,
                     uint32_t *timestamp, bool *keyframe) {
    uint32_t next=sequence_now();
    if (no_frames || *sequence==next) return false;
    const uint8_t packet[]={0,0,0,1,0x65,0x42,0x80};
    memcpy(dst,packet,sizeof(packet));*length=sizeof(packet);*sequence=next;
    *timestamp=next*50;*keyframe=true;return true;
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    current.codec = getenv("IPCAM_TEST_H264") != NULL;
    no_frames = getenv("IPCAM_TEST_NO_FRAMES") != NULL;
    ipcam_http_run();
    return 0;
}
