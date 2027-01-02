// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB378FC (SM8750P / zhiyu) quad Awinic AW88480 (PID 0x2418) SmartPA amplifier driver
// for the onepluspad-2pro-macos ErhaiAudio transport:
//   - Single I2C bus qupv3_se5_i2c (QUP1 SE5): TLMM GPIO 52 (SDA) / GPIO 53 (SCL)
//   - Four amps at 0x34 (ch1), 0x35 (ch0), 0x36 (ch2), 0x37 (ch3)
//   - Reset GPIOs: 106 (0x34), 128 (0x35), 120 (0x36), 108 (0x37); sets EGPIO_ENABLE (bit 12)
//     when EGPIO_PRESENT (bit 11) is set so Island-owned pins 106/108 can be driven by Apps TLMM.
//   - Sec TDM pins from ErhaiAudioBoard.h (GPIO 121..124).
#include "Hardware.h"
#include "ErhaiAudioBoard.h"
#include "Sm8750BitI2c.h"

namespace erhai {
namespace {

constexpr uint32_t kTlmmOeBit       = 1u << 9;
constexpr uint32_t kTlmmEgpioPres   = 1u << 11;
constexpr uint32_t kTlmmEgpioEnable = 1u << 12;

constexpr uint16_t kAw88480ChipId   = 0x2418u;
constexpr uint8_t  kAwRegId         = 0x00u;
constexpr uint8_t  kAwRegSysctrl    = 0x04u;
constexpr uint8_t  kAwRegVolume     = 0x05u;
// PID 2418, ZUXOS 2.0.10.360 profile 0. Only restore the documented
// single-bit fields from 0x1910 and 0x0891, preserving all adjacent bits.
constexpr uint8_t kAwRegLpc = 0x3a;
constexpr uint16_t kLpc = 0x0100;
constexpr uint8_t kAwRegNoiseGate = 0x52;
constexpr uint16_t kNoiseGate = 0x0001;
// AW88480 profile 0 (TB378FC aw882xx_acf.bin), inverted BCLK for AudioReach.
// AMPPD and PWDN are active high. Keep both mutes set during transitions.
constexpr uint16_t kPlaying = 0x9050;
constexpr uint16_t kMuted = kPlaying | 0x4100;
constexpr uint16_t kStandby = kMuted | 3;

struct AmpDesc {
    uint8_t addr;
    unsigned resetGpio;
    unsigned slot;
};

constexpr AmpDesc kAmps[4] = {
    {0x34u, 106u, 1u},
    {0x35u, 128u, 0u},
    {0x36u, 120u, 2u},
    {0x37u, 108u, 3u},
};

struct Pin {
    Mmio reg{};
    uint32_t ctl = 0;
    uint32_t io = 0;
};

Pin gSda, gScl;
Pin gTdm[4];
sm8750i2c::BitI2c gI2c;
bool gBusMuxed = false;
uint8_t gPresentMask = 0;

void delayUs(void *, unsigned us) {
    uint64_t interval = 0;
    nanoseconds_to_absolutetime(uint64_t(us) * 1000ULL, &interval);
    const uint64_t start = mach_absolute_time();
    while (mach_absolute_time() - start < interval) asm volatile("yield");
}

uint32_t i2cCtl(uint32_t found, bool low) {
    uint32_t base = (found & ~0x23fu) | 3u;
    if (base & kTlmmEgpioPres) base |= kTlmmEgpioEnable;
    return base | (low ? kTlmmOeBit : 0u);
}

bool mapPin(Pin &pin, unsigned number) {
    if (pin.reg.map) return true;
    if (!pin.reg.open(ERHAI_AUDIO_TLMM + uint64_t(number) * 0x1000ULL, 4096)) return false;
    pin.ctl = pin.reg.read(0);
    pin.io = pin.reg.read(4);
    return true;
}

void restorePin(Pin &pin) {
    if (!pin.reg.map) return;
    pin.reg.write(4, pin.io & 2u);
    pin.reg.write(0, pin.ctl);
    pin.reg.close();
}

void setResetLine(unsigned gpio, bool releaseHigh) {
    Mmio m{};
    if (!m.open(ERHAI_AUDIO_TLMM + uint64_t(gpio) * 0x1000ULL, 4096)) return;
    uint32_t ctl = m.read(0);
    if (ctl & kTlmmEgpioPres) ctl |= kTlmmEgpioEnable;
    ctl = (ctl & ~(0xfu << 2)) | kTlmmOeBit;
    m.write(0, ctl);
    m.write(4, releaseHigh ? 2u : 0u);
    m.close();
}

void ensureMuxed() {
    if (gBusMuxed) return;
    gSda.reg.write(4, 0);
    gScl.reg.write(4, 0);
    gSda.reg.write(0, i2cCtl(gSda.ctl, false));
    gScl.reg.write(0, i2cCtl(gScl.ctl, false));
    gBusMuxed = true;
    delayUs(nullptr, 12);
}

void finishBurst() {
    if (!gBusMuxed) return;
    gSda.reg.write(0, gSda.ctl);
    gScl.reg.write(0, gScl.ctl);
    gBusMuxed = false;
}

bool readReg16(uint8_t addr, uint8_t reg, uint16_t &val) {
    uint8_t rx[2] = {0, 0};
    if (gI2c.writeRead(addr, &reg, 1, rx, 2) != sm8750i2c::I2c::ok) return false;
    val = uint16_t((unsigned(rx[0]) << 8) | rx[1]);
    return true;
}

bool writeReg16(uint8_t addr, uint8_t reg, uint16_t val) {
    uint8_t tx[3] = {reg, uint8_t(val >> 8), uint8_t(val & 0xffu)};
    return gI2c.write(addr, tx, 3) == sm8750i2c::I2c::ok;
}

// Called only during a muted start. A failed read must never become a zero write.
bool setField(uint8_t addr, uint8_t reg, uint16_t mask, bool enabled) {
    uint16_t before = 0;
    if (!readReg16(addr, reg, before)) return false;
    const uint16_t bits = enabled ? mask : 0;
    if ((before & mask) == bits) return true;
    const uint16_t target = uint16_t((before & ~mask) | bits);
    uint16_t after = 0;
    return writeReg16(addr, reg, target) && readReg16(addr, reg, after) &&
           (after & mask) == bits;
}

}  // namespace

bool ampsProbe() {
    if (!mapPin(gSda, erhai_i2c_pins[0]) || !mapPin(gScl, erhai_i2c_pins[1])) {
        IOLog("Tb378fcAudio: failed to map I2C pins %u/%u\n", erhai_i2c_pins[0], erhai_i2c_pins[1]);
        return false;
    }
    gI2c.configure({nullptr,
        [](void *, bool high) { gSda.reg.write(0, i2cCtl(gSda.ctl, !high)); },
        [](void *, bool high) { gScl.reg.write(0, i2cCtl(gScl.ctl, !high)); },
        [](void *) { return (gSda.reg.read(4) & 1u) != 0u; },
        [](void *) { return (gScl.reg.read(4) & 1u) != 0u; },
        delayUs}, 5, 2000);

    for (unsigned i = 0; i < 4; ++i) setResetLine(kAmps[i].resetGpio, true);
    IOSleep(3);

    gPresentMask = 0;
    ensureMuxed();
    for (unsigned i = 0; i < 4; ++i) {
        uint16_t id = 0;
        if (readReg16(kAmps[i].addr, kAwRegId, id) && id == kAw88480ChipId) {
            gPresentMask |= uint8_t(1u << i);
            IOLog("Tb378fcAudio: AW88480[%u] @ 0x%02x id=0x%04x OK\n", i, kAmps[i].addr, id);
        } else {
            IOLog("Tb378fcAudio: AW88480[%u] @ 0x%02x probe failed (id=0x%04x)\n", i, kAmps[i].addr, id);
        }
    }
    finishBurst();
    return gPresentMask != 0;
}

static bool clockReady(uint8_t addr) {
    uint16_t status = 0;
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        IOSleep(2);
        if (!readReg16(addr, 1, status)) return false;
        if ((status & 0x11) == 0x11) return true;
    }
    IOLog("AW88480 addr=%x SYSST=%04x clock timeout\n", addr, status);
    return false;
}

static bool lockPll(uint8_t addr) {
    if (clockReady(addr)) return true;
    // PID 0x2418 PLL mode retry. Return to the profile CCO setting.
    return writeReg16(addr, 0x25, 0x8301) && clockReady(addr) &&
           writeReg16(addr, 0x25, 0xa301) && clockReady(addr);
}

int ampsOff(void *) {
    if (!gPresentMask) return 0;
    ensureMuxed();
    bool ok = true;
    for (unsigned i = 0; i < 4; ++i) {
        if (!(gPresentMask & (1u << i))) continue;
        const auto addr = kAmps[i].addr;
        if (!writeReg16(addr, kAwRegSysctrl, kMuted)) ok = false;
        IOSleep(1);
        if (!writeReg16(addr, kAwRegSysctrl, kStandby)) ok = false;
    }
    finishBurst();
    return ok ? 0 : -1;
}

int ampsOn(void *) {
    if (gPresentMask != 0xf) return -1;
    ensureMuxed();
    for (const auto &amp : kAmps) {
        const auto addr = amp.addr;
        // 48 kHz, eight 32-bit slots. Disable feedback TX for playback.
        if (!writeReg16(addr, kAwRegSysctrl, kStandby) ||
            !writeReg16(addr, 0x25, 0xa301) ||
            !writeReg16(addr, kAwRegVolume, 0x20c0) ||
            !writeReg16(addr, 6, 0x25e8) ||
            !writeReg16(addr, 7, uint16_t(0xd000u | (amp.slot * 0x111u))) ||
            !writeReg16(addr, 8, 0x24c0) ||
            // Keep LPC off through PLL acquisition, as in aw882xx_device_start.
            !setField(addr, kAwRegLpc, kLpc, false) ||
            !setField(addr, kAwRegNoiseGate, kNoiseGate, true) ||
            !writeReg16(addr, kAwRegSysctrl, kMuted | 2) ||
            !lockPll(addr) ||
            !writeReg16(addr, kAwRegSysctrl, kMuted) ||
            !clockReady(addr) ||
            !setField(addr, kAwRegLpc, kLpc, true)) goto failure;
    }
    // Confirm all four slot assignments while muted.
    for (const auto &amp : kAmps) {
        uint16_t slot = 0;
        if (!readReg16(amp.addr, 7, slot) || slot != (0xd000u | (amp.slot * 0x111u))) {
            IOLog("TB378FC: AW88480 slot check failed at 0x%x\n", unsigned(amp.addr));
            goto failure;
        }
    }
    for (const auto &amp : kAmps) {
        if (!writeReg16(amp.addr, kAwRegSysctrl, kPlaying)) goto failure;
    }
    finishBurst();
    IOLog("TB378FC: AW88480 quad slot check passed, LPC and gate active\n");
    return 0;
failure:
    ampsOff(nullptr);
    return -1;
}

bool tdmPins(bool enable) {
    if (!enable) {
        for (auto &p : gTdm) restorePin(p);
        return true;
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (!mapPin(gTdm[i], erhai_tdm_pins[i])) return false;
        /* Function 1 = Sec MI2S / TDM on SM8750 GPIO 121..124, 8 mA drive. */
        uint32_t ctl = (gTdm[i].ctl & ~0x3ffu) | (1u << 2) | (3u << 6);
        if (ctl & kTlmmEgpioPres) ctl |= kTlmmEgpioEnable;
        gTdm[i].reg.write(0, ctl);
    }
    return true;
}

}  // namespace erhai
