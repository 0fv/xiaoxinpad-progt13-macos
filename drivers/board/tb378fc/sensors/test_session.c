/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <string.h>
#include "SensorsRpc.c"

static SsrCore core;
static uint8_t arena[SSR_ARENA_BYTES];
static unsigned scenario, sends;
static uint64_t tick, listener;
static uint64_t time_ms(void *p) { (void)p; return tick; }
static int allowed(void *p) { (void)p; return scenario != 4; }
static void reply(uint64_t id, uint32_t value) {
    uint8_t r[12];
    put64(r,id);
    put32(r+8,value);
    ssr_core_receive(&core,r,sizeof r);
}
static void wait_ms(void *p, uint32_t ms) {
    (void)p;
    tick += ms;
    assert(tick < 5000);
    if (scenario == 2 && tick > 500) {
        assert(core.tb_state == TbWaitDrain);
        reply(listener,SSR_EINTERRUPTED);
    } else if (scenario == 3) ssr_core_channel(&core,0);
    else if (scenario == 4) reply(listener,SSR_EINTERRUPTED);
}
static int send_msg(void *p, const uint8_t *m, uint32_t n) {
    (void)p;
    assert(n == SSR_MESSAGE);
    ++sends;
    if (sends == 1) {
        listener = get64(m+8);
        assert(get32(m+16)==kHandleListener);
        return 0;
    }
    assert(sends == 2 && get32(m+16)==kHandleInit && get32(m+20)==SC(kMethodRelease,1,0));
    assert(get64(m+24)==bus(&core,core.cfg.arena_pa+SSR_ARENA_BYTES-kPage));
    assert(sar_get32(arena+SSR_ARENA_BYTES-kPage+kPrimIn)==1);
    assert(sar_get32(arena+kPrimIn)==42);
    assert(get64(m+8)!=listener);
    if (scenario == 0) reply(listener,SSR_EINTERRUPTED);
    if (scenario != 3) reply(get64(m+8),scenario == 5);
    if (scenario == 1 || scenario == 5) reply(listener,SSR_EINTERRUPTED);
    return 0;
}
int main(void) {
    const SsrOps ops = {.now_ms=time_ms,.wait=wait_ms,.send=send_msg,.tellable=allowed};
    for (scenario=0; scenario<6; ++scenario) {
        sends=0; tick=0;
        memset(&core,0,sizeof core);
        core.ops=&ops;
        core.cfg.arena=arena;
        core.cfg.arena_pa=0x9d200000;
        core.cfg.arena_size=SSR_ARENA_BYTES-kPage;
        core.cfg.process=1;
        core.cfg.bank=3;
        core.attached=1;
        core.phase=PhaseServe;
        core.tb_state=TbRequest;
        core.rctx=42;
        core.next_id=254;
        assert(serve_one(&core));
        if (scenario < 3) {
            assert(core.tb_state==TbParked && !core.attached && core.phase==PhaseChannel);
            assert(core.rctx==0 && core.next_id==1);
        } else if (scenario==3) assert(core.tb_state==TbRestoring);
        else assert(core.attached && core.tb_state==(scenario==4 ? TbSkipped : TbRefused));
        assert(sends == (scenario==4 ? 1u : 2u));
    }
}
