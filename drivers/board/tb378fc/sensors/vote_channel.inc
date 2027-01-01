// SPDX-License-Identifier: BSD-2-Clause-Patent
// Debug branch only. The ADSP opens SleepMon. Do not initiate a channel
// or issue LPI, panic, reset or configuration messages.
namespace tbvotes {
static Sm8750AdspChannel *channel;
static uint32_t version, state, length;
static uint8_t buffer[4096];
enum : uint32_t { Idle, Waiting, Copying, Ready, Expired };

static void link(void *, int up) {
    if (!up) __atomic_store_n(&version,0u,__ATOMIC_RELEASE);
    say("TBvotes link up=%d",up);
}
static void receive(void *, const uint8_t *p, uint32_t n) {
    if (n < 12 || n > sizeof buffer) return;
    const uint32_t type = word(p+8);
    if (type == 1) {
        __atomic_store_n(&version,word(p+4),__ATOMIC_RELEASE);
        say("TBvotes hello version=%u bytes=%u",word(p+4),n);
    } else if (type == 2) {
        uint32_t expected = Waiting;
        if (!__atomic_compare_exchange_n(&state,&expected,Copying,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
        memcpy(buffer,p,n);
        length = n;
        __atomic_store_n(&state,Ready,__ATOMIC_RELEASE);
    } else if (type == 6 && n >= 88) {
        char client[68];
        label(client,p+16,67);
        say("TBvotes uSleep client=%s request=%#x",client,word(p+84));
    }
}
static void setup() {
    static const Sm8750AdspClient callbacks = {link,receive};
    channel = sm8750_adsp_channel("sleepmonglink-apps-adsp",sizeof buffer,4,0,&callbacks,nullptr);
    say("TBvotes registered=%u",channel ? 1u : 0u);
}
} // namespace tbvotes

// Called only on the sensor worker, never from a GLINK callback or in s2idle.
extern "C" void tb378_votes_snapshot(const char *tag) {
    if (!gHavePart || !gGlinkStarted || gRestarts || gError) return;
    tbvotes::shared(tag);
    if (!tbvotes::channel || !__atomic_load_n(&tbvotes::version,__ATOMIC_ACQUIRE)) {
        say("TBvotes %s no version",tag);
        return;
    }
    uint32_t expected = tbvotes::Idle;
    if (!__atomic_compare_exchange_n(&tbvotes::state,&expected,tbvotes::Waiting,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        say("TBvotes %s unavailable state=%u",tag,expected);
        return;
    }
    const uint32_t query[4] = {16,2,2,1};
    if (sm8750_adsp_send(tbvotes::channel,query,sizeof query)) {
        __atomic_store_n(&tbvotes::state,tbvotes::Idle,__ATOMIC_RELEASE);
        say("TBvotes %s query not queued",tag);
        return;
    }
    const uint64_t start = nowMs();
    while (nowMs()-start < 110 && __atomic_load_n(&tbvotes::state,__ATOMIC_ACQUIRE) != tbvotes::Ready)
        IOSleep(2);
    if (__atomic_load_n(&tbvotes::state,__ATOMIC_ACQUIRE) != tbvotes::Ready) {
        // Protocol has no request cookie. Never attribute a late answer to a subsequent sample.
        expected = tbvotes::Waiting;
        __atomic_compare_exchange_n(&tbvotes::state,&expected,tbvotes::Expired,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        say("TBvotes %s timed out",tag);
        return;
    }
    if (!tbvotes::report(tag,tbvotes::buffer,tbvotes::length))
        say("TBvotes %s unsupported bytes=%u declared=%u",tag,tbvotes::length,tbvotes::word(tbvotes::buffer));
    __atomic_store_n(&tbvotes::state,tbvotes::Idle,__ATOMIC_RELEASE);
}
