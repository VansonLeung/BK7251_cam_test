/* USB diagnostic: receive real camera RTP through lwIP loopback, then export
 * reconstructed Annex-B. This verifies the board transport without Mac Wi-Fi. */
#include <os/os.h>
#include <os/mem.h>
#include <components/log.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ipcam.h"

static int exchange(int fd,const char *method,const char *tail,unsigned cseq,
                    const char *headers,char *response,size_t capacity)
{
    char request[384];
    int n=snprintf(request,sizeof(request),"%s rtsp://127.0.0.1:554/live%s RTSP/1.0\r\n"
        "CSeq: %u\r\n%s\r\n",method,tail,cseq,headers?headers:"");
    if (n<=0 || n>=(int)sizeof(request)) return -1;
    for (int offset=0;offset<n;) {
        int sent=send(fd,request+offset,n-offset,0); if (sent<=0) return -1; offset+=sent;
    }
    size_t used=0;
    while (used<capacity-1) {
        int received=recv(fd,response+used,capacity-1-used,0);
        if (received<=0) return -1;
        used+=received; response[used]=0;
        char *end=strstr(response,"\r\n\r\n");
        if (end) {
            char *length=strstr(response,"Content-Length:");
            unsigned body=length?(unsigned)strtoul(length+15,NULL,10):0;
            if (used>=(size_t)(end-response)+4+body)
                return !strncmp(response,"RTSP/1.0 200 ",13)?0:-1;
        }
    }
    return -1;
}

void ipcam_rtp_probe_command(char *out,int out_size,int argc,char **argv)
{
    (void)out;(void)out_size;(void)argc;(void)argv;
    if (!ipcam_config()->codec) { BK_LOGW("ipcam","QERROR select-h264\n"); return; }
    int tcp=-1,udp=-1; uint8_t *clip=NULL;
    char response[1200],session[80],headers[128];
    unsigned bytes=0,frames=0,packets=0;
    bool good=false,have_sequence=false,fragment=false;
    uint16_t expected=0;
    clip=psram_malloc(256*1024); if (!clip) goto done;
    tcp=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP); udp=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (tcp<0 || udp<0) goto done;
    struct timeval timeout={.tv_sec=2,.tv_usec=0};
    setsockopt(tcp,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    setsockopt(tcp,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
    setsockopt(udp,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    struct sockaddr_in address={0}; address.sin_family=AF_INET;
    address.sin_addr.s_addr=inet_addr("127.0.0.1"); address.sin_port=htons(25004);
    if (bind(udp,(struct sockaddr *)&address,sizeof(address))) goto done;
    address.sin_port=htons(554);
    if (connect(tcp,(struct sockaddr *)&address,sizeof(address))) goto done;
    if (exchange(tcp,"OPTIONS","",1,NULL,response,sizeof(response)) ||
        exchange(tcp,"DESCRIBE","",2,NULL,response,sizeof(response)) ||
        exchange(tcp,"SETUP","/trackID=0",3,"Transport: RTP/AVP;unicast;client_port=25004-25005\r\n",response,sizeof(response))) goto done;
    char *p=strstr(response,"Session: ");
    if (!p || sscanf(p,"Session: %79[^;\r\n]",session)!=1) goto done;
    snprintf(headers,sizeof(headers),"Session: %s\r\n",session);
    if (exchange(tcp,"PLAY","",4,headers,response,sizeof(response))) goto done;
    uint32_t deadline=rtos_get_time();
    while (frames<4 && rtos_get_time()-deadline<5000) {
        uint8_t packet[1500];
        int n=recv(udp,packet,sizeof(packet),0);
        if (n<13 || packet[0]!=0x80 || (packet[1]&127)!=96) goto done;
        uint16_t sequence=((unsigned)packet[2]<<8)|packet[3];
        if (have_sequence && sequence!=expected) goto done;
        expected=sequence+1; have_sequence=true; ++packets;
        unsigned type=packet[12]&31,offset=12;
        if (bytes+(unsigned)n+5>256*1024) goto done;
        if (type==28) {
            if (n<15) goto done;
            if (packet[13]&128) {
                if (fragment) goto done;
                memcpy(clip+bytes,"\0\0\0\1",4); bytes+=4;
                clip[bytes++]=(packet[12]&0xe0)|(packet[13]&31); fragment=true;
            } else if (!fragment) goto done;
            offset=14;
            if (packet[13]&64) fragment=false;
        } else if (type>=1 && type<=23) {
            if (fragment) goto done;
            memcpy(clip+bytes,"\0\0\0\1",4); bytes+=4;
        } else goto done;
        memcpy(clip+bytes,packet+offset,n-offset); bytes+=n-offset;
        if (packet[1]&128) { if (fragment) goto done; ++frames; }
    }
    good=frames==4;
    exchange(tcp,"TEARDOWN","",5,headers,response,sizeof(response));
done:
    if (tcp>=0) close(tcp);
    if (udp>=0) close(udp);
    if (good) {
        static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        BK_LOGI("ipcam","RTP probe: frames=%u packets=%u bytes=%u loopback-only\n",frames,packets,bytes);
        BK_LOGI("ipcam","QBEGIN %u %u\n",frames,bytes);
        for (unsigned offset=0;offset<bytes;offset+=48) {
            unsigned n=bytes-offset; if (n>48) n=48;
            char encoded[65]; unsigned written=0;
            for (unsigned i=0;i<n;i+=3) {
                unsigned v=(unsigned)clip[offset+i]<<16;
                if (i+1<n) v|=(unsigned)clip[offset+i+1]<<8;
                if (i+2<n) v|=clip[offset+i+2];
                encoded[written++]=alphabet[(v>>18)&63]; encoded[written++]=alphabet[(v>>12)&63];
                encoded[written++]=i+1<n?alphabet[(v>>6)&63]:'=';
                encoded[written++]=i+2<n?alphabet[v&63]:'=';
            }
            encoded[written]=0; BK_LOGI("ipcam","Q64 %u %s\n",offset,encoded);
            rtos_delay_milliseconds(12);
        }
        BK_LOGI("ipcam","QEND %u\n",bytes);
    } else BK_LOGW("ipcam","QERROR RTP-loopback-failed frames=%u packets=%u bytes=%u\n",frames,packets,bytes);
    if (clip) psram_free(clip);
}
