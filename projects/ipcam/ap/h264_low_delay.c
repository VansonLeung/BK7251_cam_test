#include "h264_low_delay.h"
#include <stdbool.h>
#include <string.h>

typedef struct { uint8_t data[256]; unsigned bit, limit; bool error; } bits_t;
static unsigned read_bits(bits_t *b,unsigned n)
{
    if (n>32 || b->bit+n>b->limit) { b->error=true; return 0; }
    unsigned v=0;
    while (n--) { v=(v<<1)|((b->data[b->bit/8]>>(7-b->bit%8))&1); ++b->bit; }
    return v;
}
static unsigned ue(bits_t *b)
{
    unsigned zeros=0;
    while (!b->error && !read_bits(b,1)) {
        if (++zeros>30) { b->error=true; return 0; }
    }
    return ((1u<<zeros)-1)+read_bits(b,zeros);
}
static void write_bits(bits_t *b,unsigned value,unsigned n)
{
    if (n>32 || b->bit+n>sizeof(b->data)*8) { b->error=true; return; }
    while (n--) {
        unsigned mask=1u<<(7-b->bit%8);
        if ((value>>n)&1) b->data[b->bit/8]|=mask;
        else b->data[b->bit/8]&=~mask;
        ++b->bit;
    }
}
static void write_ue(bits_t *b,unsigned v)
{
    unsigned bits=0,value=v+1;
    for (unsigned n=value;n;n>>=1) ++bits;
    write_bits(b,0,bits-1); write_bits(b,value,bits);
}
static void hrd(bits_t *b)
{
    unsigned count=ue(b)+1;
    if (count>32) { b->error=true; return; }
    read_bits(b,8);
    for (unsigned i=0;i<count;++i) { ue(b);ue(b);read_bits(b,1); }
    read_bits(b,20);
}

static int rewrite(const uint8_t *src,size_t size,uint8_t *dst,size_t capacity)
{
    bits_t b={0};
    if (size<5 || size>sizeof(b.data) || (src[0]&31)!=7) return -1;
    unsigned bytes=0,zeros=0;
    for (size_t i=1;i<size;++i) {
        if (zeros==2 && src[i]==3) {
            if (i+1>=size || src[i+1]>3) return -1;
            zeros=0; continue;
        }
        b.data[bytes++]=src[i]; zeros=src[i]==0?zeros+1:0;
    }
    b.limit=bytes*8;
    unsigned profile=read_bits(&b,8); read_bits(&b,16); ue(&b); /* flags, level, SPS id */
    if (profile!=66) return -1; /* Only the encoder mode used by this firmware. */
    ue(&b); /* log2_max_frame_num_minus4 */
    unsigned poc=ue(&b);
    if (poc==0) ue(&b);
    else if (poc==1) {
        read_bits(&b,1); ue(&b); ue(&b); /* signed values: same Exp-Golomb lengths */
        unsigned count=ue(&b);
        if (count>255) return -1;
        for (unsigned i=0;i<count;++i) ue(&b);
    } else if (poc!=2) return -1;
    unsigned references=ue(&b);
    if (references!=1) return -1;
    read_bits(&b,1); ue(&b); ue(&b); /* gaps, width, height */
    if (!read_bits(&b,1)) return -1; /* progressive only */
    read_bits(&b,1);
    if (read_bits(&b,1)) for (unsigned i=0;i<4;++i) ue(&b); /* crop */
    if (!read_bits(&b,1)) return -1; /* Preserve existing VUI, including HRD. */
    if (read_bits(&b,1) && read_bits(&b,8)==255) read_bits(&b,32); /* aspect ratio */
    if (read_bits(&b,1)) read_bits(&b,1); /* overscan */
    if (read_bits(&b,1)) {
        read_bits(&b,4); /* video format, full range */
        if (read_bits(&b,1)) read_bits(&b,24);
    }
    if (read_bits(&b,1)) { ue(&b); ue(&b); } /* chroma location */
    if (read_bits(&b,1)) { read_bits(&b,32); read_bits(&b,32); read_bits(&b,1); }
    bool nal_hrd=read_bits(&b,1); if (nal_hrd) hrd(&b);
    bool vcl_hrd=read_bits(&b,1); if (vcl_hrd) hrd(&b);
    if (nal_hrd || vcl_hrd) read_bits(&b,1);
    read_bits(&b,1); /* pic_struct_present_flag */
    unsigned restriction_at=b.bit;
    if (read_bits(&b,1)) {
        read_bits(&b,1); for (unsigned i=0;i<6;++i) ue(&b);
    }
    if (b.error || read_bits(&b,1)!=1) return -1; /* rbsp_stop_one_bit */
    while (!b.error && b.bit<b.limit) if (read_bits(&b,1)) return -1;
    if (b.error) return -1;
    b.bit=restriction_at;
    write_bits(&b,1,1); /* bitstream_restriction_flag */
    write_bits(&b,1,1); /* permit motion vectors outside picture boundaries */
    write_ue(&b,0); write_ue(&b,0); /* permissive picture/MB byte bounds */
    write_ue(&b,16); write_ue(&b,16); /* permissive motion vector bounds */
    write_ue(&b,0); /* max_num_reorder_frames: no B pictures */
    write_ue(&b,1); /* max_dec_frame_buffering: one reference */
    write_bits(&b,1,1); while (b.bit%8) write_bits(&b,0,1);
    if (b.error || !capacity) return -1;
    bytes=b.bit/8; dst[0]=src[0]; unsigned n=1; zeros=0;
    for (unsigned i=0;i<bytes;++i) {
        if (zeros>=2 && b.data[i]<=3) {
            if (n>=capacity) return -1;
            dst[n++]=3; zeros=0;
        }
        if (n>=capacity) return -1;
        dst[n++]=b.data[i]; zeros=b.data[i]==0?zeros+1:0;
    }
    return (int)n;
}

static size_t start(const uint8_t *p,size_t n,size_t from,size_t *payload)
{
    for (size_t i=from;i+2<n;++i) if (!p[i] && !p[i+1]) {
        if (p[i+2]==1) { *payload=i+3; return i; }
        if (i+3<n && !p[i+2] && p[i+3]==1) { *payload=i+4; return i; }
    }
    *payload=n; return n;
}

int ipcam_h264_low_delay(uint8_t *data,uint32_t *length,size_t capacity)
{
    if (!data || !length || *length>capacity) return -1;
    size_t begin; start(data,*length,0,&begin);
    unsigned changed=0;
    while (begin<*length) {
        size_t next,end=start(data,*length,begin,&next);
        if ((data[begin]&31)==7) {
            uint8_t patched[384];
            size_t stop=end; while (stop>begin && !data[stop-1]) --stop;
            int n=rewrite(data+begin,stop-begin,patched,sizeof(patched));
            if (n<0 || *length-(end-begin)+(unsigned)n>capacity) return -1;
            size_t new_length=*length-(end-begin)+n;
            memmove(data+begin+n,data+end,*length-end);
            memcpy(data+begin,patched,n);
            next=next-end+begin+n; *length=(uint32_t)new_length; ++changed;
        }
        begin=next;
    }
    return (int)changed;
}
