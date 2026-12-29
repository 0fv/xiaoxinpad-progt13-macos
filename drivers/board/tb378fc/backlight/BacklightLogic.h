// SPDX-License-Identifier: BSD-2-Clause-Patent
// Portable dual Awinic AW99706B (@ 0x76) backlight power policy and synchronous I2C apply/retry
// for Lenovo Xiaoxin Pad Pro GT 13 (TB378FC / zhiyu).
// Registers verified on live TB378FC hardware:
//   - 0x04: 12-bit brightness MSB [3:0]
//   - 0x05: 12-bit brightness LSB [7:0]
//   - 0x0d: config register (bit 7 = 0x80 backlight enable; preserve bits [6:0])
//   - 0x11: chip ID (0x07)
#pragma once

#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif

namespace erhaibacklight {

constexpr uint8_t kAwRegBrtHi = 0x04u;
constexpr uint8_t kAwRegBrtLo = 0x05u;
constexpr uint8_t kAwRegCfgD  = 0x0du;
constexpr uint8_t kAwRegId    = 0x11u;
constexpr uint8_t kAwBlEnMask = 0x80u;

struct LampState {
    unsigned code = 0;
    uint8_t control = 0;
    uint8_t sinks = 0;

    bool on() const { return (control & kAwBlEnMask) != 0u; }
    bool fullyOff() const { return code == 0u && (control & kAwBlEnMask) == 0u; }
};

struct PolicyState {
    bool ready = false;
    bool displayPower = false;
    bool systemAwake = true;
    unsigned target = 0;
    uint64_t seq = 0;
    uint64_t appliedSeq = 0;
    bool appliedOk = false;
    uint32_t sleepSeq = 0;

    bool wantOn() const { return ready && systemAwake && displayPower && target != 0u; }
    unsigned wantCode() const { return wantOn() ? target : 0u; }

    bool updateRequest(bool powerRequest, unsigned code, bool powerOn, bool forceSync = false) {
        const bool prevOn = wantOn();
        const unsigned prevCode = wantCode();
        if (powerRequest) displayPower = powerOn;
        else target = code;
        const bool nextOn = wantOn();
        const unsigned nextCode = wantCode();
        if (!forceSync && nextOn == prevOn && nextCode == prevCode && (seq != appliedSeq || appliedOk)) {
            return false;
        }
        ++seq;
        return true;
    }
};

template <class Io>
inline bool readLampState(Io &io, unsigned i, LampState &s)
{
    uint8_t hi = 0, lo = 0;
    if (!io.read(i, kAwRegCfgD, s.control) || !io.read(i, kAwRegId, s.sinks) ||
        !io.read(i, kAwRegBrtHi, hi) || !io.read(i, kAwRegBrtLo, lo)) {
        return false;
    }
    s.code = (unsigned(hi & 0x0fu) << 8) | unsigned(lo);
    return true;
}

template <class Io, class SleepMs>
inline bool applyLamps(Io &io, SleepMs &&sleepMs, unsigned code, bool on, uint8_t /*kSinks*/, LampState out[2])
{
    struct Burst {
        Io &io;
        ~Burst() { io.finishBurst(); }
    } burst{io};

    LampState initial[2]{};
    bool present[2] = {false, false};
    present[0] = readLampState(io, 0u, initial[0]);
    present[1] = readLampState(io, 1u, initial[1]);
    if (!present[0]) {
        return false;
    }

    const unsigned actual = on ? (code > 4095u ? 4095u : code) : 0u;
    bool ok = true;
    for (unsigned i = 0; i < 2; ++i) {
        if (!present[i]) continue;
        const uint8_t wantCfg = on ? uint8_t(initial[i].control | kAwBlEnMask)
                                   : uint8_t(initial[i].control & ~kAwBlEnMask);
        if (!on && (initial[i].control & kAwBlEnMask)) {
            if (!io.write(i, kAwRegCfgD, wantCfg)) ok = false;
        }
        if (!io.write(i, kAwRegBrtHi, uint8_t((actual >> 8) & 0x0fu)) ||
            !io.write(i, kAwRegBrtLo, uint8_t(actual & 0xffu))) {
            ok = false;
        }
        if (on && !(initial[i].control & kAwBlEnMask)) {
            sleepMs(5u);
            if (!io.write(i, kAwRegCfgD, wantCfg)) ok = false;
        }
    }

    bool complete = ok;
    for (unsigned i = 0; i < 2; ++i) {
        if (!present[i]) continue;
        if (!readLampState(io, i, out[i])) {
            complete = false;
            continue;
        }
        if (out[i].code != actual || out[i].on() != on) {
            complete = false;
        }
    }
    return complete;
}

template <class Io, class SleepMs, class NextDesired, class OnApplied>
inline bool syncLamps(Io &io, SleepMs &&sleepMs, uint8_t kSinks, NextDesired &&nextDesired,
                      OnApplied &&onApplied, LampState readback[2], unsigned maxRetries = 2u)
{
    bool lastOk = false;
    for (;;) {
        bool ready = false, on = false;
        unsigned code = 0;
        uint64_t seq = 0;
        nextDesired(ready, code, on, seq);
        if (!ready) return false;
        bool done = false;
        for (unsigned attempt = 0u; attempt <= maxRetries; ++attempt) {
            done = applyLamps(io, sleepMs, code, on, kSinks, readback);
            if (done) break;
            bool r2 = false, on2 = false;
            unsigned c2 = 0;
            uint64_t seq2 = 0;
            nextDesired(r2, c2, on2, seq2);
            if (!r2 || seq2 != seq) break;
        }
        onApplied(seq, done, code, on, readback);
        lastOk = done;

        bool rNext = false, onNext = false;
        unsigned cNext = 0;
        uint64_t seqNext = 0;
        nextDesired(rNext, cNext, onNext, seqNext);
        if (!rNext || seqNext == seq) break;
    }
    return lastOk;
}

inline void formatSleepLine(char *buf, size_t cap, uint32_t sleepSeq, bool readOk, const LampState s[2])
{
    if (!buf || !cap) return;
    const bool off = readOk && s[0].fullyOff();
    snprintf(buf, cap,
             "ErhaiBacklight: sleep #%u: AW99706B %s (code %u/%u, cfg0d 0x%x/0x%x, id 0x%x/0x%x)",
             sleepSeq, off ? "off" : "ON",
             s[0].code, s[1].code,
             unsigned(s[0].control), unsigned(s[1].control),
             unsigned(s[0].sinks), unsigned(s[1].sinks));
}

}  // namespace erhaibacklight
