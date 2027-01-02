// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only accessed by the existing battery worker. No polling or wake requests.
struct TbStandbyMeter {
    struct Sample { uint64_t ms; int uah, soc, uv; } last, candidate, before;
    uint64_t slept, wake;
    unsigned seq;
    bool skip, pending;
    void resume(uint64_t now, uint64_t duration, bool outstanding) {
        before = last;
        last = candidate = {};
        wake = now;
        slept = duration;
        skip = outstanding;
        pending = true;
        ++seq;
    }
    void counter(uint64_t now, int uah, int soc, int uv) {
        candidate = {};
        if (skip) { skip = false; return; }
        candidate = {now, uah, soc, uv};
    }
    void usb(uint64_t now, int online) {
        const Sample s = candidate;
        candidate = {};
        if (!s.ms || now < s.ms || now - s.ms > 1000) { last = {}; return; }
        if (pending) {
            pending = false;
            const bool fresh = before.ms && before.ms <= wake && wake-before.ms <= 6500 &&
                               s.ms >= wake && s.ms-wake <= 6500;
            const bool ok = fresh && !online && slept >= 60000 &&
                before.uah >= s.uah && s.uah > 0 && before.uah <= 15000000;
            IOLog("TBstandby pair seq=%u valid=%u sleep_ms=%llu pre_ms=%llu post_ms=%llu pre_uah=%d post_uah=%d pre_soc=%d post_soc=%d pre_uv=%d post_uv=%d online=%d\n",
                  seq,unsigned(ok),(unsigned long long)slept,
                  (unsigned long long)(before.ms && wake>=before.ms ? wake-before.ms : UINT64_MAX),
                  (unsigned long long)(s.ms>=wake ? s.ms-wake : UINT64_MAX),
                  before.uah,s.uah,before.soc,s.soc,before.uv,s.uv,online);
        }
        if (!last.ms || online)
            IOLog("TBstandby sample ms=%llu uah=%d soc=%d uv=%d online=%d\n",
                  (unsigned long long)s.ms,s.uah,s.soc,s.uv,online);
        last = online ? Sample{} : s;
    }
};
