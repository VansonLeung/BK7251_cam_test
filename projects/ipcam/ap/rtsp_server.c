/* One live viewer, RTSP/1.0 control and RFC 6184 H.264 over unicast UDP.
 * No retransmit queue: congestion abandons the access unit and requests an IDR. */
#ifdef IPCAM_HOST_TEST
#include "host_shim.h"
#else
#include <os/os.h>
#include <os/mem.h>
#include <components/log.h>
#include <components/system.h>
#include <driver/trng.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include <lwip/tcp.h>
#endif
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <errno.h>
#include "ipcam.h"
#include "rtp_h264.h"
#include "rtp_send_budget.h"

#ifndef IPCAM_RTSP_PORT
#define IPCAM_RTSP_PORT 554
#endif
#ifndef IPCAM_RTP_PORT
#define IPCAM_RTP_PORT 5004
#endif
#define SESSION_TIMEOUT 60000u
static beken_mutex_t stats_lock;
static ipcam_rtp_status_t stats;

static uint32_t random32(void)
{
#ifdef IPCAM_HOST_TEST
    return (uint32_t)rand();
#else
    return (uint32_t)bk_rand();
#endif
}

void ipcam_rtp_status(ipcam_rtp_status_t *out)
{
    if (stats_lock) rtos_lock_mutex(&stats_lock);
    *out=stats;
    if (stats_lock) rtos_unlock_mutex(&stats_lock);
}

typedef struct {
    int control, rtp, rtcp;
    struct sockaddr_in peer, destination, feedback;
    bool setup, playing, wait_key;
    uint32_t id, sequence, last_control, last_report, last_capture, last_send, last_idr;
    uint32_t timestamp_base, capture_base;
    bool have_origin;
    rtp_h264_t stream;
    uint8_t *frame;
} session_t;

static int respond(int fd, unsigned cseq, const char *status,
                    const char *headers, const char *body)
{
    char response[1600];
    int n=snprintf(response,sizeof(response),"RTSP/1.0 %s\r\nCSeq: %u\r\n"
        "Server: BK7258-FPV\r\n%sContent-Length: %u\r\n\r\n%s",
        status,cseq,headers?headers:"",body?(unsigned)strlen(body):0,body?body:"");
    if (n<0 || n>=(int)sizeof(response)) return -1;
    for (int offset=0; offset<n;) {
        int sent=send(fd,response+offset,n-offset,0);
        if (sent<=0) return -1;
        offset+=sent;
    }
    return 0;
}

static bool header(const char *request, const char *name, char *value, size_t capacity)
{
    size_t n=strlen(name);
    const char *p=strstr(request,"\r\n");
    while (p && p[2] && p[2]!='\r') {
        p+=2;
        const char *end=strstr(p,"\r\n");
        if (!end) return false;
        if ((size_t)(end-p)>n && !strncasecmp(p,name,n) && p[n]==':') {
            p+=n+1; while (*p==' ' || *p=='\t') ++p;
            size_t length=end-p;
            if (length>=capacity) return false;
            memcpy(value,p,length); value[length]=0; return true;
        }
        p=end;
    }
    return false;
}

static bool number(const char *text, unsigned *value)
{
    if (!*text) return false;
    unsigned v=0;
    for (;*text;++text) {
        if (*text<'0' || *text>'9' || v>100000000u) return false;
        v=v*10+(*text-'0');
    }
    *value=v; return true;
}

static int udp_bind(unsigned port)
{
    int fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (fd<0) return -1;
    struct sockaddr_in address={0}; address.sin_family=AF_INET;
    address.sin_port=htons(port); address.sin_addr.s_addr=htonl(INADDR_ANY);
    if (bind(fd,(struct sockaddr *)&address,sizeof(address))) { close(fd); return -1; }
    return fd;
}

static void close_media(session_t *s)
{
    if (s->rtcp>=0 && s->playing) {
        uint32_t bye[2]={htonl(0x81cb0001),htonl(s->stream.ssrc)};
        sendto(s->rtcp,bye,sizeof(bye),MSG_DONTWAIT,
               (struct sockaddr *)&s->feedback,sizeof(s->feedback));
    }
    if (s->rtp>=0) close(s->rtp);
    if (s->rtcp>=0) close(s->rtcp);
    if (s->frame) psram_free(s->frame);
    s->rtp=s->rtcp=-1; s->frame=NULL; s->playing=s->setup=false;
    rtos_lock_mutex(&stats_lock); stats.active=0; rtos_unlock_mutex(&stats_lock);
}

static bool valid_path(const char *uri, bool track)
{
    const char *path=uri;
    if (!strncmp(uri,"rtsp://",7)) {
        path=strchr(uri+7,'/');
        if (!path) return false;
    }
    return !strcmp(path,track?"/live/trackID=0":"/live") ||
        (!track && !strcmp(path,"/live/"));
}

static bool session_header(session_t *s, const char *request)
{
    char value[80], expected[16];
    if (!header(request,"Session",value,sizeof(value))) return false;
    char *extra=strchr(value,';'); if (extra) *extra=0;
    snprintf(expected,sizeof(expected),"%08x",(unsigned)s->id);
    return s->setup && !strcmp(value,expected);
}

static bool client_ports(char *transport, unsigned *rtp, unsigned *rtcp)
{
    /* Restrict destination to the RTSP peer; never accept third-party redirects. */
    bool unicast=false, found=false;
    char *save=NULL;
    char *token=strtok_r(transport,";",&save);
    if (!token || (strcmp(token,"RTP/AVP") && strcmp(token,"RTP/AVP/UDP"))) return false;
    while ((token=strtok_r(NULL,";",&save))) {
        while (*token==' ') ++token;
        char extra;
        if (!strcmp(token,"unicast")) unicast=true;
        else if (!strncmp(token,"client_port=",12)) {
            if (found || sscanf(token+12,"%u-%u%c",rtp,rtcp,&extra)!=2) return false;
            found=true;
        } else if (strcmp(token,"mode=play") && strcmp(token,"mode=\"PLAY\"")) return false;
    }
    return unicast && found && *rtp>=1024 && *rtp<65535 && *rtcp==*rtp+1;
}

/* Return nonzero to close the control connection. */
static int request(session_t *s, const char *text)
{
    char method[24], uri[256], version[24], value[256], headers[512];
    unsigned cseq=0, length=0;
    if (!header(text,"CSeq",value,sizeof(value)) || !number(value,&cseq) ||
        sscanf(text,"%23s %255s %23s",method,uri,version)!=3 || strcmp(version,"RTSP/1.0"))
        return respond(s->control,cseq,"400 Bad Request",NULL,NULL) || 1;
    if (header(text,"Content-Length",value,sizeof(value)) &&
        (!number(value,&length) || length)) {
        respond(s->control,cseq,"413 Request Entity Too Large",NULL,NULL); return 1;
    }
    if (!strcmp(method,"OPTIONS"))
        return respond(s->control,cseq,"200 OK","Public: OPTIONS, DESCRIBE, SETUP, PLAY, GET_PARAMETER, TEARDOWN\r\n",NULL);
    bool track=!strcmp(method,"SETUP");
    if (!valid_path(uri,track)) return respond(s->control,cseq,"404 Not Found",NULL,NULL);
    if (!strcmp(method,"DESCRIBE")) {
        if (!ipcam_config()->codec) return respond(s->control,cseq,"503 Service Unavailable",NULL,NULL);
        char sdp[512];
        snprintf(sdp,sizeof(sdp),"v=0\r\no=- %u 1 IN IP4 " IPCAM_IP "\r\n"
            "s=BK7258 FPV\r\nc=IN IP4 " IPCAM_IP "\r\nt=0 0\r\n"
            "a=control:*\r\na=range:npt=now-\r\nm=video 0 RTP/AVP 96\r\n"
            "a=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1\r\n"
            "a=control:trackID=0\r\n",(unsigned)s->id);
        snprintf(headers,sizeof(headers),"Content-Type: application/sdp\r\nContent-Base: rtsp://" IPCAM_IP ":%u/live/\r\n",IPCAM_RTSP_PORT);
        return respond(s->control,cseq,"200 OK",headers,sdp);
    }
    if (!strcmp(method,"SETUP")) {
        unsigned rtp=0,rtcp=0;
        if (s->setup) return respond(s->control,cseq,"455 Method Not Valid in This State",NULL,NULL);
        if (!ipcam_config()->codec) return respond(s->control,cseq,"503 Service Unavailable",NULL,NULL);
        if (!header(text,"Transport",value,sizeof(value)) || !client_ports(value,&rtp,&rtcp))
            return respond(s->control,cseq,"461 Unsupported Transport",NULL,NULL);
        s->rtp=udp_bind(IPCAM_RTP_PORT); s->rtcp=udp_bind(IPCAM_RTP_PORT+1);
        s->frame=psram_malloc(IPCAM_H264_CAPACITY);
        if (s->rtp<0 || s->rtcp<0 || !s->frame) {
            close_media(s); return respond(s->control,cseq,"503 Service Unavailable",NULL,NULL);
        }
        s->destination=s->feedback=s->peer;
        s->destination.sin_port=htons(rtp); s->feedback.sin_port=htons(rtcp);
        s->setup=true;
        snprintf(headers,sizeof(headers),"Session: %08x;timeout=60\r\n"
            "Transport: RTP/AVP;unicast;client_port=%u-%u;server_port=%u-%u;ssrc=%08X\r\n",
            (unsigned)s->id,rtp,rtcp,IPCAM_RTP_PORT,IPCAM_RTP_PORT+1,(unsigned)s->stream.ssrc);
        return respond(s->control,cseq,"200 OK",headers,NULL);
    }
    if (!session_header(s,text)) return respond(s->control,cseq,"454 Session Not Found",NULL,NULL);
    snprintf(headers,sizeof(headers),"Session: %08x\r\n",(unsigned)s->id);
    if (!strcmp(method,"PLAY")) {
        /* A repeated PLAY is idempotent; keep timestamps and sequence numbers. */
        s->playing=true; s->wait_key=true; s->sequence=0;
        ipcam_request_keyframe();
        rtos_lock_mutex(&stats_lock); stats.active=1; rtos_unlock_mutex(&stats_lock);
        return respond(s->control,cseq,"200 OK",headers,NULL);
    }
    if (!strcmp(method,"GET_PARAMETER")) return respond(s->control,cseq,"200 OK",headers,NULL);
    if (!strcmp(method,"TEARDOWN")) { respond(s->control,cseq,"200 OK",headers,NULL); return 1; }
    return respond(s->control,cseq,"405 Method Not Allowed",NULL,NULL);
}

static int udp_attempt(void *arg, const uint8_t *packet, size_t n)
{
    session_t *s=arg;
    int sent=sendto(s->rtp,packet,n,MSG_DONTWAIT,
                    (struct sockaddr *)&s->destination,sizeof(s->destination));
    return sent==(int)n ? 0 : sent<0 ? errno : EIO;
}
static uint32_t send_now(void *arg) { (void)arg; return rtos_get_time(); }
static void send_yield(void *arg) { (void)arg; rtos_delay_milliseconds(1); }

static int send_packet(void *arg, const uint8_t *packet, size_t n)
{
    session_t *s=arg;
    rtp_send_ops_t ops={udp_attempt,send_now,send_yield,s};
    rtp_send_result_t result;
    int rc=rtp_send_bounded(&ops,packet,n,s->last_capture,&result);
    if (!result.retries && !rc) return 0;
    rtos_lock_mutex(&stats_lock);
    stats.send_retries+=result.retries;
    if (result.retries && !rc) ++stats.recovered_packets;
    if (rc) {
        if (result.error==ETIMEDOUT) ++stats.age_drops;
        else ++stats.send_errors;
    }
    if (result.error) stats.last_send_errno=result.error;
    rtos_unlock_mutex(&stats_lock);
    return rc;
}

static void media(session_t *s)
{
    uint32_t n=0,time=0,previous=s->sequence;
    bool key=false;
    if (!ipcam_copy_h264(s->frame,&n,&s->sequence,&time,&key)) return;
    if (previous && s->sequence!=previous+1) s->wait_key=true;
    if (s->wait_key && !key) { ipcam_request_keyframe(); return; }
    if (key) s->wait_key=false;
    s->last_capture=time;
    if (!s->have_origin) { s->capture_base=time; s->have_origin=true; }
    uint32_t timestamp=s->timestamp_base+(time-s->capture_base)*90u;
    int result=rtp_h264_send(&s->stream,s->frame,n,timestamp,send_packet,s);
    uint32_t now=rtos_get_time(),age=now-time;
    rtos_lock_mutex(&stats_lock);
    stats.packets=s->stream.packets; stats.octets=s->stream.octets;
    if (result) ++stats.dropped;
    else { ++stats.frames; stats.last_age_ms=age; if (age>stats.max_age_ms) stats.max_age_ms=age; }
    rtos_unlock_mutex(&stats_lock);
    if (result) { s->wait_key=true; ipcam_request_keyframe(); }
    else s->last_send=now;
    if (now-s->last_report>=1000) {
        uint8_t report[56];
        size_t size=rtp_h264_report(&s->stream,now,s->stream.timestamp+(now-s->last_send)*90u,report);
        sendto(s->rtcp,report,size,MSG_DONTWAIT,(struct sockaddr *)&s->feedback,sizeof(s->feedback));
        s->last_report=now;
    }
}

static bool feedback(session_t *s)
{
    uint8_t data[512]; struct sockaddr_in from; socklen_t length=sizeof(from);
    int n=recvfrom(s->rtcp,data,sizeof(data),MSG_DONTWAIT,(struct sockaddr *)&from,&length);
    if (n<4 || from.sin_addr.s_addr!=s->feedback.sin_addr.s_addr || from.sin_port!=s->feedback.sin_port) return false;
    for (int offset=0;offset+4<=n;) {
        uint8_t *p=data+offset;
        unsigned size=(((unsigned)p[2]<<8)|p[3])*4+4;
        if ((p[0]>>6)!=2 || size<4 || size>(unsigned)(n-offset)) return false;
        if (p[1]==203) return true;
        if (p[1]==206 && size>=12 && (p[0]&31)==1) ipcam_request_keyframe();
        offset+=size;
    }
    s->last_control=rtos_get_time();
    return false;
}

static void serve(int server, int fd, struct sockaddr_in peer)
{
    session_t s={0}; s.control=fd; s.rtp=s.rtcp=-1; s.peer=peer;
    s.id=random32()^rtos_get_time(); if (!s.id) s.id=1;
    s.stream.ssrc=random32(); if (!s.stream.ssrc) s.stream.ssrc=1;
    s.stream.sequence=(uint16_t)random32();
    s.timestamp_base=random32(); s.last_control=rtos_get_time();
    char input[2048]; size_t used=0;
    rtos_lock_mutex(&stats_lock); memset(&stats,0,sizeof(stats)); rtos_unlock_mutex(&stats_lock);
    for (;;) {
        fd_set reads; FD_ZERO(&reads); FD_SET(fd,&reads); FD_SET(server,&reads);
        int maximum=fd>server?fd:server;
        if (s.rtcp>=0) { FD_SET(s.rtcp,&reads); if (s.rtcp>maximum) maximum=s.rtcp; }
        struct timeval timeout={.tv_sec=0,.tv_usec=2000};
        int rc=select(maximum+1,&reads,NULL,NULL,&timeout);
        if (rc<0 && errno!=EINTR) break;
        if (rc>0 && FD_ISSET(server,&reads)) {
            /* Only one FPV viewer owns the radio budget. Busy clients close fast. */
            int extra=accept(server,NULL,NULL); if (extra>=0) close(extra);
        }
        if (rc>0 && s.rtcp>=0 && FD_ISSET(s.rtcp,&reads) && feedback(&s)) break;
        if (rc>0 && FD_ISSET(fd,&reads)) {
            int n=recv(fd,input+used,sizeof(input)-1-used,0);
            if (n<=0) break;
            used+=n; input[used]=0;
            char *end;
            bool done=false;
            while ((end=strstr(input,"\r\n\r\n"))) {
                size_t size=end+4-input; char save=input[size]; input[size]=0;
                done=request(&s,input)!=0; input[size]=save;
                if (done) break;
                memmove(input,input+size,used-size); used-=size; input[used]=0;
                s.last_control=rtos_get_time();
            }
            if (done || used==sizeof(input)-1) break;
        }
        if (rtos_get_time()-s.last_control>(s.setup ? SESSION_TIMEOUT : 5000u)) break;
        if (s.playing) media(&s);
    }
    close_media(&s); close(fd);
}

void ipcam_rtsp_run(void)
{
    if (rtos_init_mutex(&stats_lock)!=BK_OK) return;
    int server=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (server<0) return;
    int yes=1; setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    struct sockaddr_in address={0}; address.sin_family=AF_INET;
    address.sin_port=htons(IPCAM_RTSP_PORT); address.sin_addr.s_addr=htonl(INADDR_ANY);
    if (bind(server,(struct sockaddr *)&address,sizeof(address)) || listen(server,2)) {
        BK_LOGE("ipcam","RTSP bind/listen failed\n"); close(server); return;
    }
    for (;;) {
        struct sockaddr_in peer; socklen_t size=sizeof(peer);
        int fd=accept(server,(struct sockaddr *)&peer,&size);
        if (fd<0) { rtos_delay_milliseconds(20); continue; }
        struct timeval timeout={.tv_sec=0,.tv_usec=200000};
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
        setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes));
        serve(server,fd,peer);
    }
}
