// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB378FC smp2p_sleepstate.ko: AP bit 12 is set at probe and resume.
// The reverse bit is a wake event, not an acknowledgement.
namespace tb378sleep {
constexpr uint32_t awakeBit = 1u << 12;
static int entry = -1;
static uint64_t holdUntil;
static bool seen, wasReady;
static uint32_t previous, events;

// DSP worker only, before the first LPASS doorbell and PAS start.
static int prepare() {
    int index = qcom_smp2p_add_entry(&gP2p, "sleepstate");
    if (index < 0) {
        say("TBsleep no SMP2P slot");
        return -1;
    }
    qcom_smp2p_update(&gP2p,index,awakeBit,awakeBit);
    return index;
}
static void publish(int index) {
    if (index < 0) return;
    wasReady = true; // initial publication follows the successful ready handshake
    __atomic_store_n(&entry,index,__ATOMIC_RELEASE);
    say("TBsleep init entry=%d awake=%#x",index,awakeBit);
}

// Only the DSP worker inspects inbound SMEM. Do not negotiate a second
// time or consume slave-kernel's change flags.
static bool observe(uint32_t slave, bool restarted) {
    if (__atomic_load_n(&entry,__ATOMIC_ACQUIRE) < 0 ||
        qcom_smp2p_check_in(gP2p.in,0,kRemotePid)) return false;
    if (!(slave & kReady) || (slave & kFatal)) {
        seen = false;
        wasReady = false;
        return false;
    }
    const bool reannounce = restarted || !wasReady;
    if (reannounce) seen = false;
    wasReady = true;
    const int i = qcom_smp2p_find_in(&gP2p,"sleepstate_see");
    if (i < 0) { seen = false; return reannounce; }
    const uint32_t value = qcom_smp2p_in_value(&gP2p,i);
    if (!seen) say("TBsleep SEE initial=%#x",value);
    else if ((value ^ previous) & 1u) {
        __atomic_store_n(&holdUntil,nowMs()+200,__ATOMIC_RELEASE);
        if (++events <= 8 || events % 64 == 0)
            say("TBsleep SEE event=%u value=%#x",events,value);
    }
    previous = value;
    seen = true;
    return reannounce;
}

// A restart ACK and restoring the current AP level share one doorbell.
static void service(uint32_t *value, uint32_t *changed) {
    const auto oldAck = gP2p.ssr_acked;
    const int ring = qcom_smp2p_service(&gP2p,"slave-kernel",value,changed);
    const bool recovered = observe(*value,oldAck != gP2p.ssr_acked);
    if (ring || recovered) kickSmp2p();
}

// Serialized platform actions are the sole writer after publication.
// PreSleep runs after driver quiescence. PostResume also runs on cancel.
static void transition(bool awake) {
    const int index = __atomic_load_n(&entry,__ATOMIC_ACQUIRE);
    if (index < 0) return;
    if (!awake) {
        const uint64_t until = __atomic_load_n(&holdUntil,__ATOMIC_ACQUIRE);
        const uint64_t now = nowMs();
        // Bound the delay to one original 200 ms wake window per attempt.
        if (until > now && until-now <= 200) IOSleep(static_cast<unsigned>(until-now));
    }
    if (!qcom_smp2p_update(&gP2p,index,awakeBit,awake ? awakeBit : 0u)) return;
    // Same barrier and doorbell as kickSmp2p, without touching the DSP
    // worker's non-atomic diagnostic counters from the platform thread.
    wr(gIpcc,kIpccSend,ipccId(kClientLpass,kSignalSmp2p));
    say("TBsleep %s value=%#x",awake ? "resume" : "suspend",qcom_smp2p_out_value(&gP2p,index));
}
} // namespace tb378sleep
