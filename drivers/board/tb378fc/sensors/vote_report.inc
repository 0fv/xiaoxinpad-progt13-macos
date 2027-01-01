// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only SleepMon v2 and SMEM layouts. Protocol reference: OnePlusOSS
// android_kernel_oneplus_sm8750 @6028f47f, drivers/soc/qcom/adsp_sleepmon.c
// and sysmon_subsystem_stats.c. No DSP control operations.
namespace tbvotes {
static uint32_t word(const uint8_t *b) {
    return b[0] | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
}
static unsigned long long wide(const uint8_t *b) {
    return word(b) | (static_cast<unsigned long long>(word(b+4)) << 32);
}
static void label(char *dst, const uint8_t *src, unsigned limit) {
    unsigned n = 0;
    while (n < limit && src[n]) {
        dst[n] = src[n] >= 32 && src[n] < 127 ? char(src[n]) : '?';
        ++n;
    }
    dst[n] = 0;
}
static bool report(const char *tag, const uint8_t *b, uint32_t n) {
    // 16-byte aligned message prefix, 16-byte collection header,
    // sixteen 136-byte records, then 96-byte aggregate and status.
    if (n < 2316 || word(b+8) != 2 || word(b) > n || word(b) < 2316) return false;
    const uint32_t count = word(b+2308);
    say("TBvotes %s answer v=%u bytes=%u status=%u count=%u layout=%u stamp=%llu",
        tag, word(b+4), n, unsigned(b[2304]), count, word(b+2312), wide(b+24));
    if (count > 16 || b[2304] != 1) return false;
    const uint8_t *agg = b+2208;
    say("TBvotes %s agg mips=%u mpps=%u clk=%u ddr=%llu/%llu latency=%u",
        tag, word(agg), word(agg+4), word(agg+8), wide(agg+16), wide(agg+24), word(agg+64));
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *r = b+32+i*136;
        char name[25], pd[21];
        label(name,r,24);
        label(pd,r+84,20);
        say("TBvotes %s #%u client=%s pd=%s id=%u valid=%u on=%u mips=%u mpps=%u floor=%u bw=%llu lat=%u island=%#x tick=%llu",
            tag,i,name,pd,word(r+24),unsigned(r[40]),word(r+44),word(r+48),word(r+56),
            word(r+60),wide(r+64),word(r+80),word(r+104),wide(r+32));
    }
    return true;
}
static void shared(const char *tag) {
    uint32_t bytes = 0;
    const volatile uint8_t *pd = item(624, &bytes);
    if (pd && bytes >= 52 && !(reinterpret_cast<uintptr_t>(pd) & 3u)) {
        const volatile uint32_t *p = reinterpret_cast<const volatile uint32_t *>(pd);
        say("TBvotes %s smem624 v=%u lat=%u stamp=%u pd:active %u:%u %u:%u %u:%u %u:%u %u:%u",
            tag,p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8],p[9],p[10],p[11],p[12]);
    } else say("TBvotes %s no smem624",tag);
    const volatile uint8_t *stats = item(634,&bytes);
    if (stats && !(reinterpret_cast<uintptr_t>(stats) & 3u)) {
        for (unsigned blocks = 0; blocks < 32 && bytes >= 4; ++blocks) {
            const volatile uint32_t *p = reinterpret_cast<const volatile uint32_t *>(stats);
            const uint32_t h = p[0], len = (h >> 16) & 4095u;
            if (len < 4 || len > bytes || (len & 3)) break;
            if ((h >> 28) == 2 && len >= 36) {
                say("TBvotes %s smem634 v=%u clk=%u ab=%x:%08x ib=%x:%08x latency=%u stamp=%x:%08x",
                    tag,h & 65535u,p[1],p[3],p[2],p[5],p[4],p[6],p[8],p[7]);
                return;
            }
            stats += len;
            bytes -= len;
        }
    }
    say("TBvotes %s no smem634 events",tag);
}
} // namespace tbvotes
