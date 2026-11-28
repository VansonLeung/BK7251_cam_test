#include "rtp_h264.h"
#include <string.h>

static void put32(uint8_t *p, uint32_t v)
{ p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v; }

static size_t start_code(const uint8_t *p, size_t n, size_t from, size_t *payload)
{
    for (size_t i=from; i+2<n; ++i) {
        if (p[i] || p[i+1]) continue;
        if (p[i+2]==1) { *payload=i+3; return i; }
        if (i+3<n && !p[i+2] && p[i+3]==1) { *payload=i+4; return i; }
    }
    *payload=n; return n;
}

static int emit(rtp_h264_t *s, uint8_t *p, size_t n, bool marker,
                uint32_t timestamp, rtp_send_fn send_packet, void *ctx)
{
    p[0]=0x80; p[1]=96 | (marker ? 0x80 : 0);
    p[2]=s->sequence>>8; p[3]=s->sequence;
    put32(p+4,timestamp); put32(p+8,s->ssrc);
    /* Consume a sequence number even when local transmission fails. */
    ++s->sequence;
    if (send_packet(ctx,p,n)) return -1;
    ++s->packets; s->octets+=(uint32_t)n-12; s->timestamp=timestamp;
    return 0;
}

int rtp_h264_send(rtp_h264_t *s, const uint8_t *data, size_t length,
                  uint32_t timestamp, rtp_send_fn send_packet, void *ctx)
{
    if (!s || !data || !send_packet) return -1;
    size_t begin;
    if (start_code(data,length,0,&begin)==length) return -1;
    unsigned sent=0;
    uint8_t packet[IPCAM_RTP_MTU];
    while (begin<length) {
        size_t next, end=start_code(data,length,begin,&next);
        while (end>begin && !data[end-1]) --end; /* Annex-B trailing_zero_8bits */
        size_t n=end-begin;
        if (!n || (data[begin]&0x80) || !(data[begin]&31) || (data[begin]&31)>=24) return -1;
        bool last=next==length;
        if (n<=IPCAM_RTP_MTU-12) {
            memcpy(packet+12,data+begin,n);
            if (emit(s,packet,n+12,last,timestamp,send_packet,ctx)) return -1;
        } else {
            uint8_t indicator=(data[begin]&0xe0)|28, type=data[begin]&31;
            size_t offset=1;
            while (offset<n) {
                size_t chunk=n-offset;
                if (chunk>IPCAM_RTP_MTU-14) chunk=IPCAM_RTP_MTU-14;
                bool final=offset+chunk==n;
                packet[12]=indicator;
                packet[13]=type | (offset==1 ? 0x80 : 0) | (final ? 0x40 : 0);
                memcpy(packet+14,data+begin+offset,chunk);
                if (emit(s,packet,chunk+14,last&&final,timestamp,send_packet,ctx)) return -1;
                offset+=chunk;
            }
        }
        ++sent; begin=next;
    }
    return sent ? 0 : -1;
}

size_t rtp_h264_report(const rtp_h264_t *s, uint32_t ms, uint32_t timestamp, uint8_t *p)
{
    memset(p,0,56);
    p[0]=0x80; p[1]=200; p[3]=6; put32(p+4,s->ssrc);
    put32(p+8,ms/1000); put32(p+12,(uint32_t)(((uint64_t)(ms%1000)<<32)/1000));
    put32(p+16,timestamp); put32(p+20,s->packets); put32(p+24,s->octets);
    p[28]=0x81; p[29]=202; p[31]=6; put32(p+32,s->ssrc);
    p[36]=1; p[37]=15; memcpy(p+38,"bk7258@camera-1",15);
    return 56;
}
