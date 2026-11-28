#include "rtp_send_budget.h"
#include "ipcam.h"
#include <errno.h>

int rtp_send_bounded(const rtp_send_ops_t *ops,const uint8_t *packet,size_t length,
                    uint32_t captured,rtp_send_result_t *result)
{
    *result=(rtp_send_result_t){0};
    uint32_t started=ops->now(ops->context);
    for (;;) {
        if (ops->now(ops->context)-captured>IPCAM_LIVE_MAX_AGE_MS) {
            result->error=ETIMEDOUT; return -1;
        }
        if (result->retries && ops->now(ops->context)-started>8) return -1;
        int error=ops->send(ops->context,packet,length);
        if (!error) return 0;
        result->error=error;
        if ((error!=ENOMEM && error!=ENOBUFS && error!=EAGAIN && error!=EWOULDBLOCK) ||
            ops->now(ops->context)-started>=8) return -1;
        ++result->retries;
        ops->yield(ops->context);
    }
}
