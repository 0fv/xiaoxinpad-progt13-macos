// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB378FC (Lenovo Xiaoxin Pad Pro GT 13 / zhiyu) quad Awinic AW88480 (aw882xx_smartpa) speaker amplifiers.
//
// Hardware facts (dtbo_60.dts fragment@94, vboot_dtb_06.dts qupv3_se5_i2c, aw882xx_acf.bin):
//   - I2C bus: i2c5 (QUP1 SE5) -> TLMM GPIO 52 (SDA), GPIO 53 (SCL), bit-banged open-drain via BitI2c.h.
//   - 4 amps:
//       Spk0 (ch0): addr 0x35, reset TLMM GPIO 128 (0x80), ACF dev_index 0
//       Spk1 (ch1): addr 0x34, reset TLMM GPIO 106 (0x6a), ACF dev_index 1
//       Spk2 (ch2): addr 0x36, reset TLMM GPIO 120 (0x78), ACF dev_index 2
//       Spk3 (ch3): addr 0x37, reset TLMM GPIO 108 (0x6c), ACF dev_index 3
//   - Note: stock aw882xx_acf.bin (5204 B) uses ACF dataType=7 ([AWEN][0.0.1] AW88480);
//     Stage 3B hardware bring-up will verify AW88480 chip ID and register/ACF profile loading.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <stdint.h>
#include <string.h>

#include "BitI2c.h"
#include "Tb322fcAddonFw.h"
#include "Tb322fcAw88461.h"

namespace {

constexpr uint64_t kTlmmBasePa = 0x0f100000ull;
constexpr uint32_t kPinSda = 52u;   /* i2c5 (QUP1 SE5) SDA */
constexpr uint32_t kPinScl = 53u;   /* i2c5 (QUP1 SE5) SCL */
constexpr uint32_t kPinResetSpk0 = 128u;  /* 0x35 ch0 (0x80) */
constexpr uint32_t kPinResetSpk1 = 106u;  /* 0x34 ch1 (0x6a) */
constexpr uint32_t kPinResetSpk2 = 120u;  /* 0x36 ch2 (0x78) */
constexpr uint32_t kPinResetSpk3 = 108u;  /* 0x37 ch3 (0x6c) */

constexpr uint8_t kRegId = 0x00u;
constexpr uint8_t kRegSysSt = 0x01u;
constexpr uint8_t kRegSysIntM = 0x03u;
constexpr uint8_t kRegSysCtrl = 0x04u;
constexpr uint8_t kRegSysCtrl2 = 0x05u;
constexpr uint8_t kRegI2sCtrl1 = 0x06u;
constexpr uint8_t kRegNgCtrl3 = 0x5eu;

constexpr uint16_t kChipId = 0x2418u;  /* Live-verified TB378FC AW88480 chip ID */
constexpr uint16_t kSoftReset = 0x55aau;
constexpr uint16_t kBitPwdn = 1u << 0;
constexpr uint16_t kBitAmpPd = 1u << 1;
constexpr uint16_t kBitHMute = 1u << 8;
constexpr uint16_t kBitTxEn = 1u << 13;
constexpr uint16_t kBitUlsHMute = 1u << 15;
constexpr uint16_t kMaskVol = 0x3ffu;
constexpr uint16_t kBitNoiseGate = 1u << 0;
constexpr uint16_t kMaskPllLock = (1u << 4) | (1u << 0);
constexpr uint16_t kBitBoostReady = 1u << 9;
constexpr uint16_t kBitSwitching = 1u << 8;
constexpr uint16_t kMaskFaults = (1u << 14) | (1u << 11) | (1u << 5) | (1u << 3) | (1u << 1);

constexpr uint32_t kAcfMagic = 0x0a15f908u;
constexpr uint32_t kAcfDdeTypeDevIndex = 2u;
constexpr uint32_t kAcfDataTypeReg = 4u;
constexpr uint32_t kAcfDataTypeMultiBins = 7u;
constexpr uint16_t kAcfProfileMusic = 0u;

struct PinMap {
    IOMemoryMap *map = nullptr;
    uintptr_t va = 0;
    uint32_t origCtl = 0;
    uint32_t origIo = 0;
};

struct AmpDev {
    const char *name;
    uint8_t addr;
    uint16_t devIndex;
    uint32_t resetGpio;
    PinMap resetPin;
    uint16_t profileVol = 0;
    uint16_t profileTxEn = 0;
    bool present = false;
    bool powered = false;
    bool faulted = false;
};

IOLock *gLock = nullptr;
PinMap gSda, gScl;
pianoaudio::BitI2c gI2c;
bool gBusReady = false;
bool gBusMuxed = false;
int gVolumePercent = 80;
bool gMuted = false;

AmpDev gAmps[4] = {
    {"Spk0", 0x35u, 0u, kPinResetSpk0},
    {"Spk1", 0x34u, 1u, kPinResetSpk1},
    {"Spk2", 0x36u, 2u, kPinResetSpk2},
    {"Spk3", 0x37u, 3u, kPinResetSpk3},
};

inline uint32_t rd32(uintptr_t addr)
{
    uint32_t v;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
    return v;
}

inline void wr32(uintptr_t addr, uint32_t v)
{
    __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(addr) : "memory");
}

inline void dsb()
{
    __asm__ volatile("dsb sy" ::: "memory");
}

inline uint16_t le16(const uint8_t *p)
{
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

inline uint32_t le32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

void delayUs(void *, unsigned us)
{
    uint64_t interval = 0;
    nanoseconds_to_absolutetime(uint64_t(us) * 1000ull, &interval);
    const uint64_t start = mach_absolute_time();
    while (mach_absolute_time() - start < interval) {
        __asm__ volatile("yield");
    }
}

bool mapPin(PinMap &p, uint32_t gpio)
{
    if (p.va) {
        return true;
    }
    IODeviceMemory *mem = IODeviceMemory::withRange(kTlmmBasePa + uint64_t(gpio) * 0x1000ull, 0x1000u);
    p.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(mem);
    if (!p.map) {
        return false;
    }
    p.va = uintptr_t(p.map->getVirtualAddress());
    p.origCtl = rd32(p.va);
    p.origIo = rd32(p.va + 4u);
    return true;
}

// Open-drain GPIO control: drive low (func=0, OE=1, IO=0) or release (func=0, OE=0, pull-up).
uint32_t i2cPinCtl(uint32_t origCtl, bool driveLow)
{
    uint32_t ctl = origCtl & ~(0x3ffu);  // clear pull[1:0], func[5:2], drv[8:6], oe[9]
    ctl |= 3u;                           // pull-up
    ctl |= (1u << 6);                    // 4 mA drive
    if (driveLow) {
        ctl |= (1u << 9);                // OE=1 (IO_OUT is 0)
    }
    return ctl;
}

void sdaSet(void *, bool release)
{
    wr32(gSda.va, i2cPinCtl(gSda.origCtl, !release));
    dsb();
}

void sclSet(void *, bool release)
{
    wr32(gScl.va, i2cPinCtl(gScl.origCtl, !release));
    dsb();
}

bool sdaGet(void *)
{
    return (rd32(gSda.va + 4u) & 1u) != 0;
}

bool sclGet(void *)
{
    return (rd32(gScl.va + 4u) & 1u) != 0;
}

void muxBus()
{
    if (gBusMuxed) {
        return;
    }
    wr32(gSda.va + 4u, 0u);
    wr32(gScl.va + 4u, 0u);
    wr32(gSda.va, i2cPinCtl(gSda.origCtl, false));
    wr32(gScl.va, i2cPinCtl(gScl.origCtl, false));
    dsb();
    gBusMuxed = true;
    delayUs(nullptr, 25);
}

void restoreBus()
{
    if (!gBusMuxed) {
        return;
    }
    wr32(gSda.va + 4u, gSda.origIo & 2u);
    wr32(gScl.va + 4u, gScl.origIo & 2u);
    wr32(gSda.va, gSda.origCtl);
    wr32(gScl.va, gScl.origCtl);
    dsb();
    gBusMuxed = false;
}

void setResetLine(AmpDev &amp, bool assertReset)
{
    // Reset pin is active-low: assertReset=true -> output low (0), false -> output high (2).
    // Set eGPIO apps-enable (bit 12) when eGPIO-present (bit 11) is set (e.g. GPIO 106/108).
    wr32(amp.resetPin.va + 4u, assertReset ? 0u : 2u);
    uint32_t ctl = (amp.resetPin.origCtl & ~(0x3ffu)) | (0u << 6) | (1u << 9);  // func=0, 2mA, no-pull, OE=1
    if (amp.resetPin.origCtl & (1u << 11)) {
        ctl |= (1u << 12);
    }
    wr32(amp.resetPin.va, ctl);
    dsb();
}

bool regRead(uint8_t addr, uint8_t reg, uint16_t *out)
{
    muxBus();
    uint8_t rx[2] = {};
    const pianoaudio::I2c r = gI2c.writeRead(addr, &reg, 1u, rx, 2u);
    if (r != pianoaudio::I2c::ok) {
        return false;
    }
    *out = uint16_t((uint16_t(rx[0]) << 8) | rx[1]);
    return true;
}

bool regWrite(uint8_t addr, uint8_t reg, uint16_t val)
{
    muxBus();
    const uint8_t tx[3] = {reg, uint8_t(val >> 8), uint8_t(val & 0xffu)};
    return gI2c.write(addr, tx, 3u) == pianoaudio::I2c::ok;
}

bool regUpdate(uint8_t addr, uint8_t reg, uint16_t mask, uint16_t val)
{
    uint16_t cur = 0;
    if (!regRead(addr, reg, &cur)) {
        return false;
    }
    const uint16_t next = uint16_t((cur & ~mask) | (val & mask));
    return regWrite(addr, reg, next);
}

uint16_t calcAttenuation(const AmpDev &amp)
{
    if (gMuted || gVolumePercent <= 0) {
        return 1023u;
    }
    const uint32_t vol = uint32_t(gVolumePercent >= 100 ? 1023u : (gVolumePercent * 1023u) / 100u);
    const uint32_t att = uint32_t(amp.profileVol) + (1023u - vol);
    return uint16_t(att > 1023u ? 1023u : att);
}

bool fadeVolume(AmpDev &amp, int from, int to, unsigned delayPerStepUs)
{
    const int step = from < to ? 64 : -64;
    while (from != to) {
        if (!regUpdate(amp.addr, kRegSysCtrl2, kMaskVol, uint16_t(from > 1023 ? 1023 : (from < 0 ? 0 : from)))) {
            return false;
        }
        delayUs(nullptr, delayPerStepUs);
        if (step > 0) {
            from = (from + step < to) ? (from + step) : to;
        } else {
            from = (from + step > to) ? (from + step) : to;
        }
    }
    return regUpdate(amp.addr, kRegSysCtrl2, kMaskVol, uint16_t(to > 1023 ? 1023 : (to < 0 ? 0 : to)));
}

bool loadProfileFromAcf(AmpDev &amp, const uint8_t *acf, uint32_t acfLen)
{
    if (!acf || acfLen < 80u || le32(acf) != kAcfMagic) {
        IOLog("TB322FC Audio: AW88461 %s bad ACF header\n", amp.name);
        return false;
    }
    const uint32_t ddtSize = le32(acf + 52u);
    const uint32_t ddtNum = le32(acf + 56u);
    const uint32_t hdrOff = le32(acf + 60u);
    if (!ddtNum || (ddtSize % ddtNum) != 0 || hdrOff + ddtSize > acfLen) {
        IOLog("TB322FC Audio: AW88461 %s invalid ACF DDE table\n", amp.name);
        return false;
    }
    const uint32_t entrySize = ddtSize / ddtNum;
    if (entrySize < 44u) {
        return false;
    }

    const uint8_t *regData = nullptr;
    uint32_t regBytes = 0;
    for (uint32_t i = 0; i < ddtNum; ++i) {
        const uint8_t *e = acf + hdrOff + i * entrySize;
        const uint32_t type = le32(e + 0u);
        const uint16_t devIdx = le16(e + 20u);
        const uint16_t devProf = le16(e + 26u);
        const uint32_t dataType = le32(e + 28u);
        const uint32_t dataSize = le32(e + 32u);
        const uint32_t dataOff = le32(e + 36u);
        if (type != kAcfDdeTypeDevIndex || devIdx != amp.devIndex ||
            devProf != kAcfProfileMusic ||
            dataOff > acfLen || dataSize > acfLen - dataOff) {
            continue;
        }
        if (dataType == kAcfDataTypeReg && dataSize >= 4u && (dataSize % 4u) == 0) {
            regData = acf + dataOff;
            regBytes = dataSize;
            break;
        }
        if (dataType == kAcfDataTypeMultiBins && dataSize >= 144u) {
            // AW88480 ACF v1.0.1 MULTI_BINS wrapper: sub-bin 0 holds plaintext (reg, val) pairs.
            const uint8_t *blob = acf + dataOff;
            const uint32_t sub0Off = 60u + le32(blob + 64u);
            const uint32_t sub0Len = le32(blob + 68u);
            if (sub0Off <= dataSize && sub0Len >= 68u && sub0Len <= dataSize - sub0Off) {
                const uint8_t *inner = blob + sub0Off;
                const uint32_t regCnt = le32(inner + 60u);
                const uint32_t bytes = regCnt * 4u;
                if (regCnt > 0u && bytes <= sub0Len - 64u) {
                    regData = inner + 64u;
                    regBytes = bytes;
                    break;
                }
            }
        }
    }
    if (!regData) {
        IOLog("TB378FC Audio: AW88480 %s MUSIC profile missing in ACF\n", amp.name);
        return false;
    }

    // Validate register ranges before writing (AW88480 uses 0x03..0x89).
    for (uint32_t off = 0; off < regBytes; off += 4u) {
        const uint16_t reg = le16(regData + off);
        const uint16_t val = le16(regData + off + 2u);
        if (reg == 0xffu && val == 0u) {
            continue;
        }
        const bool ok = (reg >= 0x03u && reg <= 0x89u);
        if (!ok) {
            IOLog("TB378FC Audio: AW88480 %s rejected reg %#x in ACF\n", amp.name, reg);
            return false;
        }
    }

    if (!regWrite(amp.addr, kRegId, kSoftReset)) {
        return false;
    }
    restoreBus();
    IOSleep(2);

    unsigned written = 0;
    for (uint32_t off = 0; off < regBytes; off += 4u) {
        const uint16_t reg = le16(regData + off);
        uint16_t val = le16(regData + off + 2u);
        if (reg == 0xffu) {
            continue;
        }
        if (reg == kRegSysIntM) {
            val = 0xffffu;
        }
        if (reg == kRegSysCtrl) {
            amp.profileTxEn = uint16_t(val & kBitTxEn);
            val = uint16_t((val | kBitPwdn | kBitAmpPd | kBitHMute | kBitUlsHMute) & ~kBitTxEn);
        }
        if (reg == kRegSysCtrl2) {
            amp.profileVol = uint16_t(val & kMaskVol);
            val = uint16_t(val | kMaskVol);
        }
        if (!regWrite(amp.addr, uint8_t(reg), val)) {
            restoreBus();
            return false;
        }
        ++written;
    }

    // Configure 48 kHz 16-bit 2ch I2S format (width=0, frame=0, | 8).
    if (!regUpdate(amp.addr, kRegI2sCtrl1, 0x3ffu, 0x0008u)) {
        restoreBus();
        return false;
    }
    restoreBus();
    IOLog("TB322FC Audio: AW88461 %s (0x%02x) loaded %u ACF regs (profVol=%u txen=%#x)\n",
          amp.name, amp.addr, written, amp.profileVol, amp.profileTxEn);
    return true;
}

bool startOneAmp(AmpDev &amp)
{
    uint16_t status = 0;
    uint16_t ng = 0;
    uint16_t readyMask = 0;
    bool locked = false;
    bool ready = false;

    if (!amp.present || amp.faulted) {
        return false;
    }
    if (amp.powered) {
        return true;
    }
    if (!regUpdate(amp.addr, kRegSysCtrl, kBitPwdn, 0u)) {
        goto fail;
    }
    amp.powered = true;
    restoreBus();
    IOSleep(3);

    for (unsigned tries = 0; tries < 50u; ++tries) {
        if (regRead(amp.addr, kRegSysSt, &status) &&
            (status & kMaskPllLock) == kMaskPllLock) {
            locked = true;
            break;
        }
        restoreBus();
        IOSleep(2);
    }
    if (!locked) {
        IOLog("TB322FC Audio: AW88461 %s PLL lock timeout (SYSST=%#x)\n", amp.name, status);
        goto fail;
    }

    if (!regUpdate(amp.addr, kRegSysCtrl, kBitAmpPd, 0u)) {
        goto fail;
    }
    restoreBus();
    IOSleep(2);

    if (!regRead(amp.addr, kRegNgCtrl3, &ng)) {
        goto fail;
    }
    readyMask = uint16_t(kMaskPllLock | kBitBoostReady);
    if (!(ng & kBitNoiseGate)) {
        readyMask = uint16_t(readyMask | kBitSwitching);
    }
    for (unsigned tries = 0; tries < 15u; ++tries) {
        if (regRead(amp.addr, kRegSysSt, &status) &&
            (status & readyMask) == readyMask) {
            ready = true;
            break;
        }
        restoreBus();
        IOSleep(2);
    }
    if (!ready || (status & kMaskFaults)) {
        IOLog("TB322FC Audio: AW88461 %s ready/fault error (SYSST=%#x want=%#x)\n",
              amp.name, status, readyMask);
        goto fail;
    }

    if (!regUpdate(amp.addr, kRegSysCtrl, kBitTxEn, amp.profileTxEn) ||
        !regUpdate(amp.addr, kRegSysCtrl, uint16_t(kBitHMute | kBitUlsHMute), gMuted ? kBitHMute : 0u) ||
        !fadeVolume(amp, 1023, int(calcAttenuation(amp)), 100)) {
        goto fail;
    }
    restoreBus();
    IOLog("TB322FC Audio: AW88461 %s powered on (SYSST=%#x att=%u)\n",
          amp.name, status, calcAttenuation(amp));
    return true;

fail:
    amp.powered = false;
    (void)regUpdate(amp.addr, kRegSysCtrl,
                    uint16_t(kBitPwdn | kBitAmpPd | kBitHMute | kBitUlsHMute | kBitTxEn),
                    uint16_t(kBitPwdn | kBitAmpPd | kBitHMute | kBitUlsHMute));
    restoreBus();
    return false;
}

void stopOneAmp(AmpDev &amp)
{
    if (!amp.present || !amp.powered) {
        return;
    }
    amp.powered = false;
    (void)regUpdate(amp.addr, kRegSysCtrl, kBitUlsHMute, kBitUlsHMute);
    (void)fadeVolume(amp, int(calcAttenuation(amp)), 1023, 300);
    (void)regUpdate(amp.addr, kRegSysCtrl, kBitHMute, kBitHMute);
    restoreBus();
    IOSleep(10);
    (void)regUpdate(amp.addr, kRegSysCtrl, kBitTxEn, 0u);
    restoreBus();
    IOSleep(2);
    (void)regUpdate(amp.addr, kRegSysCtrl, uint16_t(kBitAmpPd | kBitPwdn), uint16_t(kBitAmpPd | kBitPwdn));
    restoreBus();
}

}  // namespace

extern "C" int tb322fc_aw88461_init(void)
{
    if (!gLock) {
        gLock = IOLockAlloc();
        if (!gLock) {
            return -1;
        }
    }
    IOLockLock(gLock);
    if (!mapPin(gSda, kPinSda) || !mapPin(gScl, kPinScl)) {
        IOLockUnlock(gLock);
        IOLog("TB322FC Audio: i2c9 GPIO 4/5 map failed\n");
        return -1;
    }
    gI2c.configure({nullptr, sdaSet, sclSet, sdaGet, sclGet, delayUs}, 5u, 2000u);
    gBusReady = true;

    static const uint8_t kAcfSha[32] = {
        0xd8,0x90,0x4a,0xb3,0x8a,0x79,0x13,0x62,0x6f,0xf7,0xe5,0xee,0x4e,0xce,0x32,0x30,
        0x17,0x6d,0x0a,0x9e,0x95,0xbb,0x1b,0xd3,0x20,0xd5,0xa2,0xc5,0x39,0xf7,0xf3,0x6d,
    };
    uint8_t *acfData = nullptr;
    uint32_t acfLen = 0;
    if (tb322fc_addon_fw_load("firmware/awinic/y700-gen4-speakers.bin", 5204u, kAcfSha,
                              &acfData, &acfLen) != 0 || !acfData) {
        IOLockUnlock(gLock);
        IOLog("TB322FC Audio: failed to load AW88461 ACF from GpuAddon\n");
        return -1;
    }

    int found = 0;
    for (AmpDev &amp : gAmps) {
        if (!mapPin(amp.resetPin, amp.resetGpio)) {
            IOLog("TB322FC Audio: AW88461 %s reset gpio%u map failed\n", amp.name, amp.resetGpio);
            continue;
        }
        // Pulse active-low reset then release.
        setResetLine(amp, true);
        IOSleep(2);
        setResetLine(amp, false);
        IOSleep(5);

        uint16_t id = 0;
        const bool readOk = regRead(amp.addr, kRegId, &id);
        restoreBus();
        if (!readOk || id != kChipId) {
            IOLog("TB322FC Audio: AW88461 %s (0x%02x) probe failed (ok=%d id=%#x)\n",
                  amp.name, amp.addr, readOk ? 1 : 0, id);
            continue;
        }
        IOLog("TB322FC Audio: AW88461 %s detected at 0x%02x (ID=%#x)\n", amp.name, amp.addr, id);
        if (loadProfileFromAcf(amp, acfData, acfLen)) {
            amp.present = true;
            ++found;
        }
    }
    IOFreeData(acfData, acfLen);
    IOLockUnlock(gLock);
    return found > 0 ? 0 : -1;
}

extern "C" int tb322fc_aw88461_start(void)
{
    if (!gLock || !gBusReady) {
        return -1;
    }
    IOLockLock(gLock);
    int ok = 0;
    for (AmpDev &amp : gAmps) {
        if (startOneAmp(amp)) {
            ++ok;
        }
    }
    IOLockUnlock(gLock);
    return ok > 0 ? 0 : -1;
}

extern "C" void tb322fc_aw88461_stop(void)
{
    if (!gLock || !gBusReady) {
        return;
    }
    IOLockLock(gLock);
    for (AmpDev &amp : gAmps) {
        stopOneAmp(amp);
    }
    IOLockUnlock(gLock);
}

extern "C" void tb322fc_aw88461_set_volume(int percent, int mute)
{
    if (!gLock || !gBusReady) {
        return;
    }
    IOLockLock(gLock);
    if (percent >= 0) {
        gVolumePercent = percent > 100 ? 100 : percent;
    }
    if (mute >= 0) {
        gMuted = (mute != 0);
    }
    for (AmpDev &amp : gAmps) {
        if (!amp.present || !amp.powered) {
            continue;
        }
        (void)regUpdate(amp.addr, kRegSysCtrl, kBitHMute, gMuted ? kBitHMute : 0u);
        (void)regUpdate(amp.addr, kRegSysCtrl2, kMaskVol, calcAttenuation(amp));
    }
    restoreBus();
    IOLockUnlock(gLock);
}
