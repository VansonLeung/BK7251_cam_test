/* Real RTSP/RTP implementation, replaying a real BK7258 hardware clip. */
#include "host_shim.h"
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include "ipcam.h"

static uint8_t data[32][IPCAM_H264_CAPACITY];
static uint32_t sizes[32], count, index_now, tick_now;
static bool need_key=true, initialized;
static ipcam_config_t config={1,15,15,0x84,3};
const ipcam_config_t *ipcam_config(void) { return &config; }
void ipcam_request_keyframe(void) { need_key=true; }
bool ipcam_copy_h264(uint8_t *dst,uint32_t *size,uint32_t *sequence,uint32_t *time,bool *key)
{
    if (getenv("IPCAM_TEST_NO_FRAMES")) return false;
    uint32_t tick=rtos_get_time()/67;
    if (initialized && tick==tick_now) return false;
    tick_now=tick; initialized=true;
    if (need_key) { index_now=0; need_key=false; }
    *size=sizes[index_now]; memcpy(dst,data[index_now],*size);
    *key=index_now==0; *time=rtos_get_time(); ++*sequence;
    index_now=(index_now+1)%count;
    return true;
}
int main(int argc,char **argv)
{
    if (argc!=2) return 1;
    FILE *f=fopen(argv[1],"rb"); if (!f) return 2;
    uint32_t n;
    while (fread(&n,4,1,f)==1) {
        n=ntohl(n);
        if (!n || n>IPCAM_H264_CAPACITY || count>=32 || fread(data[count],1,n,f)!=n) return 3;
        sizes[count++]=n;
    }
    fclose(f); if (!count) return 4;
    signal(SIGPIPE,SIG_IGN); ipcam_rtsp_run(); return 0;
}
