#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 1200-byte UDP datagrams fit a normal Wi-Fi MTU without IP fragmentation. */
#define IPCAM_RTP_MTU 1200
typedef int (*rtp_send_fn)(void *context, const uint8_t *packet, size_t length);
typedef struct {
    uint32_t ssrc, timestamp, packets, octets;
    uint16_t sequence;
} rtp_h264_t;
int rtp_h264_send(rtp_h264_t *state, const uint8_t *annexb, size_t length,
                  uint32_t timestamp, rtp_send_fn send_packet, void *context);
/* Returns a compound SR + SDES packet. NTP uses uptime when no wall clock exists. */
size_t rtp_h264_report(const rtp_h264_t *state, uint32_t uptime_ms,
                        uint32_t timestamp, uint8_t *out);
