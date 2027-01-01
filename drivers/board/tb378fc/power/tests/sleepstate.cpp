// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "QcomSmp2p.h"

static QcomSmp2p gP2p{}, peer{};
static uint32_t out[QCOM_SMP2P_ITEM_BYTES/4], in[QCOM_SMP2P_ITEM_BYTES/4];
static constexpr unsigned kRemotePid=2, kReady=2, kFatal=1;
static constexpr unsigned gIpcc=1,kIpccSend=12,kClientLpass=3,kSignalSmp2p=2;
static unsigned sends,reannounce,waited;
static uint64_t clockMs=1000;
static uint64_t nowMs() { return clockMs; }
static void IOSleep(unsigned ms) { waited+=ms; clockMs+=ms; }
static void say(const char *,...) __attribute__((format(printf,1,2)));
static void say(const char *,...) {}
static void kickSmp2p(){ ++reannounce; }
static unsigned ipccId(unsigned c,unsigned s){return c<<16|s;}
static void wr(unsigned w,unsigned reg,unsigned id) {
    assert(w==gIpcc && reg==12 && id==0x30002);
    ++sends;
}
#include "../sleepstate.inc"

int main() {
    using namespace tb378sleep;
    transition(false);
    assert(!sends);
    qcom_smp2p_init_out(&gP2p,out,0,2);
    int stop=qcom_smp2p_add_entry(&gP2p,"master-kernel");
    assert(stop==0 && qcom_smp2p_update(&gP2p,stop,4,4));
    int index=prepare();
    assert(index==1 && qcom_smp2p_out_value(&gP2p,index)==0x1000);
    transition(false);
    assert(!sends);
    qcom_smp2p_init_out(&peer,in,2,0);
    peer.in=out; gP2p.in=in;
    assert(qcom_smp2p_find_in(&peer,"sleepstate")==index);
    publish(index);
    observe(kReady,false);
    assert(!seen);
    int slave=qcom_smp2p_add_entry(&peer,"slave-kernel");
    int see=qcom_smp2p_add_entry(&peer,"sleepstate_see");
    assert(slave==0 && see==1);
    observe(kReady,false);
    assert(seen && !events);
    qcom_smp2p_update(&gP2p,index,0x44,0x44);
    transition(true);
    assert(!sends);
    for (unsigned i=1;i<=100;i++) {
        transition(false); transition(false);
        assert(qcom_smp2p_in_value(&peer,index)==0x44 && sends==2*i-1);
        transition(true); transition(true); // includes cancelled attempts
        assert(qcom_smp2p_in_value(&peer,index)==0x1044 && sends==2*i);
        assert(qcom_smp2p_in_value(&peer,stop)==4);
    }
    qcom_smp2p_update(&peer,see,2,2);
    observe(kReady,false);
    assert(!events);
    qcom_smp2p_update(&peer,see,1,1);
    observe(kReady,false); observe(kReady,false);
    clockMs+=25;
    transition(false);
    assert(waited==175 && events==1);
    unsigned before=reannounce;
    assert(!observe(kFatal,false));
    uint32_t state=0, delta=0;
    qcom_smp2p_update(&peer,slave,kReady,kReady);
    in[4] |= QCOM_SMP2P_FLAG_RESTART_DONE;
    service(&state,&delta);
    assert(state==kReady && delta==kReady && (out[4]&QCOM_SMP2P_FLAG_RESTART_ACK));
    assert(reannounce==before+1 && qcom_smp2p_in_value(&peer,index)==0x44);
    service(&state,&delta);
    assert(!delta && reannounce==before+1);
    in[4] &= ~QCOM_SMP2P_FLAG_RESTART_DONE;
    service(&state,&delta);
    assert(!(out[4]&QCOM_SMP2P_FLAG_RESTART_ACK) && reannounce==before+2);
    qcom_smp2p_update(&peer,slave,kReady,0);
    service(&state,&delta);
    qcom_smp2p_update(&peer,slave,kReady,kReady);
    service(&state,&delta);
    assert(reannounce==before+3 && qcom_smp2p_in_value(&peer,index)==0x44);
    transition(true);
    qcom_smp2p_update(&peer,see,1,0);
    observe(kReady,false);
    clockMs+=201; transition(false); transition(true);
    assert(waited==175 && events==2);
    in[0]=0;
    observe(kReady,true);
    assert(reannounce==before+3);
    for(unsigned i=2;i<QCOM_SMP2P_MAX_ENTRIES;++i)
        assert(qcom_smp2p_add_entry(&gP2p,"test")==int(i));
    assert(prepare()==-1 && qcom_smp2p_in_value(&peer,stop)==4);
    puts("PASS TB378FC AP/SEE, 100 cycles, cancel, bit isolation, bounded hold, SSR and invalid tables");
}
