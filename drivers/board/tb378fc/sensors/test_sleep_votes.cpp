// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdarg>
#include <string>
static std::string logText;
static void say(const char *fmt, ...) __attribute__((format(printf,1,2)));
static void say(const char *fmt, ...) {
    va_list a; va_start(a,fmt);
    char buf[512]; vsnprintf(buf,sizeof buf,fmt,a); va_end(a);
    logText += buf; logText += "\n";
}
static uint32_t smem[16] = {};
static volatile uint8_t *item(uint16_t id,uint32_t *bytes) {
    *bytes = id == 624 ? 52 : 64;
    return reinterpret_cast<uint8_t *>(smem);
}
static bool gHavePart=true, gGlinkStarted=true, gError=false;
static unsigned gRestarts;
struct Sm8750AdspChannel {} channelStub;
struct Sm8750AdspClient {
    void (*state)(void*,int);
    void (*receive)(void*,const uint8_t*,uint32_t);
};
static const Sm8750AdspClient *cb;
static Sm8750AdspChannel *sm8750_adsp_channel(const char *name,unsigned size,unsigned count,
        int initiator,const Sm8750AdspClient *c,void *) {
    assert(!strcmp(name,"sleepmonglink-apps-adsp") && size>=2352 && count && !initiator);
    cb=c;return &channelStub;
}
static unsigned calls,clockMs,probes;
static uint32_t packet[588];
static int sm8750_adsp_send(Sm8750AdspChannel *,const void *p,unsigned n) {
    const uint32_t expected[4]={16,2,2,1};
    if (n==16 && static_cast<const uint8_t*>(p)[8]==3) {
        const uint32_t harmless[4]={16,2,3,1};
        assert(!memcmp(harmless,p,16));
        ++probes;
        uint32_t reply[22]={88,2,6,0};
        auto raw=reinterpret_cast<uint8_t*>(reply);
        memcpy(raw+16,"client_a",9);
        reply[21]=0x37;
        for(unsigned i=0;i<88;++i) cb->receive(nullptr,raw,i);
        reply[0]=89;cb->receive(nullptr,raw,88);
        reply[0]=88;cb->receive(nullptr,raw,88);
        memset(raw+16,'z',67);
        cb->receive(nullptr,raw,88);
        return 0;
    }
    assert(n==16 && !memcmp(expected,p,n));
    if (++calls == 1) cb->receive(nullptr,reinterpret_cast<uint8_t*>(packet),sizeof packet);
    return 0;
}
static uint64_t nowMs(){return clockMs;}
static void IOSleep(unsigned ms){clockMs+=ms;}
#include "vote_report.inc"
#include "vote_channel.inc"
int main() {
    tbvotes::setup();
    cb->state(nullptr,1);
    tb378_votes_snapshot("silent");
    assert(!calls);
    smem[0]=0x20000000u | (36u<<16) | 2;
    smem[1]=111;
    packet[0]=sizeof packet; packet[1]=2; packet[2]=1;
    auto bytes=reinterpret_cast<uint8_t*>(packet);
    cb->receive(nullptr,bytes,sizeof packet);
    packet[2]=2;packet[576]=1;packet[577]=1;
    memcpy(bytes+32,"demo",5);memcpy(bytes+116,"sensors",8);
    packet[34]=2;
    for(unsigned i=0;i<sizeof packet;++i) assert(!tbvotes::report("short",bytes,i));
    tb378_votes_snapshot("entry");
    assert(calls==1 && logText.find("client=demo pd=sensors")!=std::string::npos);
    assert(logText.find("island=0x2")!=std::string::npos);
    assert(logText.find("clk=111")!=std::string::npos);
    packet[577]=17;
    assert(!tbvotes::report("excess",bytes,sizeof packet));
    packet[577]=1;
    tb378_votes_snapshot("deadline");
    cb->receive(nullptr,bytes,sizeof packet);
    tb378_votes_snapshot("late");
    assert(calls==2 && clockMs==230 && probes==1 && tbvotes::reports==2);
    assert(logText.find("uSleep client=client_a request=0x37")!=std::string::npos);
    assert(logText.find("entry LPI window reports=2")!=std::string::npos);
    packet[2]=1;packet[1]=1;
    cb->receive(nullptr,bytes,sizeof packet);
    tbvotes::diagnose("old");
    packet[1]=2;cb->receive(nullptr,bytes,sizeof packet);
    packet[2]=5;cb->receive(nullptr,bytes,sizeof packet);
    tbvotes::diagnose("halt");
    assert(probes==1 && tbvotes::halted);
    puts("PASS DSPPM, bounded LPI diagnostic, disabled panic/SSR, NPA replies, version and timeout guards");
}
