#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct {
    int (*send)(void *context,const uint8_t *packet,size_t length);
    uint32_t (*now)(void *context);
    void (*yield)(void *context);
    void *context;
} rtp_send_ops_t;
typedef struct { unsigned retries; int error; } rtp_send_result_t;
/* send returns 0 on acceptance, otherwise errno. Never resend accepted data. */
int rtp_send_bounded(const rtp_send_ops_t *ops,const uint8_t *packet,size_t length,
                    uint32_t captured_ms,rtp_send_result_t *result);
