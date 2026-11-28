#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "rtp_send_budget.h"

typedef struct { uint32_t now; unsigned fail,attempts,accepted,step; int error; } fake_t;
static int transmit(void *arg,const uint8_t *p,size_t n)
{
    (void)p; (void)n; fake_t *s=arg; ++s->attempts;
    if (s->fail) { --s->fail; return s->error; }
    ++s->accepted; return 0;
}
static uint32_t now(void *arg) { return ((fake_t *)arg)->now; }
static void yield(void *arg) { fake_t *s=arg; s->now+=s->step; }
static int run(fake_t *s,uint32_t captured,rtp_send_result_t *r)
{
    const uint8_t packet[]={1,2,3};
    rtp_send_ops_t ops={transmit,now,yield,s};
    return rtp_send_bounded(&ops,packet,sizeof(packet),captured,r);
}
int main(void)
{
    rtp_send_result_t r;
    fake_t s={.now=1000,.step=1};
    assert(run(&s,1000,&r)==0 && s.attempts==1 && s.accepted==1 && !r.retries);
    s=(fake_t){.now=1000,.fail=2,.step=1,.error=ENOMEM};
    assert(run(&s,1000,&r)==0 && s.now==1002 && s.accepted==1 && r.retries==2);
    s=(fake_t){.now=1000,.fail=100,.step=1,.error=ENOMEM};
    assert(run(&s,1000,&r)==-1 && s.now==1008 && !s.accepted && s.attempts==9);
    s=(fake_t){.now=1000,.fail=2,.step=1,.error=EINVAL};
    assert(run(&s,1000,&r)==-1 && s.now==1000 && s.attempts==1 && !r.retries);
    s=(fake_t){.now=1000,.fail=100,.step=1,.error=ENOMEM};
    assert(run(&s,881,&r)==-1 && s.now==1002 && r.error==ETIMEDOUT && s.attempts==2);
    s=(fake_t){.now=1000,.step=1};
    assert(run(&s,879,&r)==-1 && !s.attempts && r.error==ETIMEDOUT);
    s=(fake_t){.now=0xfffffffe,.fail=3,.step=1,.error=EAGAIN};
    assert(run(&s,0xfffffffe,&r)==0 && s.now==1 && s.attempts==4 && s.accepted==1);
    s=(fake_t){.now=1000,.fail=1,.step=10,.error=ENOMEM};
    assert(run(&s,1000,&r)==-1 && s.now==1010 && s.attempts==1);
    puts("PASS: eight bounded UDP send scenarios; no accepted packet retransmitted");
    return 0;
}
