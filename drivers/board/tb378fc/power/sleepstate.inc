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
    __atomic_store_n(&entry,index,__ATOMIC_RELEASE);
    say("TBsleep init entry=%d awake=%#x",index,awakeBit);
}

// Only the DSP worker inspects inbound SMEM. Do not negotiate a second
// time or consume slave-kernel's change flags.
static void observe(uint32_t slave, bool restarted) {
    if (__atomic_load_n(&entry,__ATOMIC_ACQUIRE) < 0 ||
        qcom_smp2p_check_in(gP2p.in,0,kRemotePid)) return;
    if (restarted || (slave & kFatal)) seen = false;
    if ((slave & kReady) && !(slave & kFatal)) {
        // Our outbound item survives a peer restart. Reannounce its
        // current level without overwriting a concurrent sleep transition.
        if (restarted || !wasReady) kickSmp2p();
        wasReady = true;
    } else {
        wasReady = false;
        return;
    }
    const int i = qcom_smp2p_find_in(&gP2p,"sleepstate_see");
    if (i < 0) { seen = false; return; }
    const uint32_t value = qcom_smp2p_in_value(&gP2p,i);
    if (!seen) say("TBsleep SEE initial=%#x",value);
    else if ((value ^ previous) & 1u) {
        __atomic_store_n(&holdUntil,nowMs()+200,__ATOMIC_RELEASE);
        if (++events <= 8 || events % 64 == 0)
            say("TBsleep SEE event=%u value=%#x",events,value);
    }
    previous = value;
    seen = true;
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
