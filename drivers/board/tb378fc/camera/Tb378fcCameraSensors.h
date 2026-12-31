// SPDX-License-Identifier: GPL-2.0-only
// Dual camera sensor driver for Lenovo Xiaoxin Pad Pro GT 13 (TB378FC / zhiyu):
//   Rear:  OmniVision OV13B10 (I2C 0x36, chip ID 0x300b = 0x0d42, 4 lanes, 560 MHz link, 19.2 MHz MCLK)
//   Front: GalaxyCore GC08A8  (I2C 0x31, chip ID 0x03f0 = 0x08a8, 4 lanes, 336 MHz link, 19.2 MHz MCLK)
// Retains the erhaicamera::SmartSens<Ops> interface expected by Sm8750Camera (CameraPower.h / CameraStream.h).
#pragma once
#include "SmartSensTables.h"
#include <stddef.h>
#include <stdint.h>

namespace erhaicamera {

enum class Sensor { rear, front };
enum class Rail { dovdd, rearDvdd, frontDvdd, avdd, vaf, phyRear, phyFront, phyPll };
constexpr bool shared(Rail r) { return r == Rail::phyRear || r == Rail::phyFront || r == Rail::phyPll; }

struct BoardSensor {
    unsigned address, mclk, mclkHz, phy, linkHz, lanes;
    unsigned sda, scl, reset, resetPpid;
};

struct Mode { unsigned width, height, hts, vts, pixelRate; };

constexpr Mode mode(Sensor s, bool bin) {
    return s == Sensor::rear
        ? Mode{bin ? 2104u : 4208u, bin ? 1560u : 3120u, 1176u, 3196u, 448000000u}
        : Mode{3264u, 2448u, 3652u, 2548u, 268800000u};
}

constexpr unsigned idReg(Sensor s) { return s == Sensor::rear ? 0x300bu : 0x03f0u; }
constexpr unsigned chipId(Sensor s) { return s == Sensor::rear ? 0x0d42u : 0x08a8u; }
constexpr unsigned phyTimerRcg(unsigned phy) { return 0x10004u + 0x20u * phy; }
constexpr unsigned phyTimerBranch(unsigned phy) { return phyTimerRcg(phy) + 0x18u; }
constexpr unsigned phyBranch(unsigned phy) { return phyTimerRcg(phy) + 0x1cu; }

// Quantize OV13B10 analog gain (in 1/1024 units, 1024..15872 -> 1.0x..15.5x) to 8.8 fixed-point
// register value (0x0100..0x0f80), matching stock com.qti.sensor.ov13b10_txd_rear.so step rules:
// 1/16x in [1,2), 1/8x in [2,4), 1/4x in [4,8), 1/2x in [8,15.5].
constexpr unsigned ov13b10RegGain(unsigned gain1024) {
    unsigned g = gain1024 >> 2; // 1/256 units (0x100 = 1.0x)
    if (g < 0x100u) g = 0x100u;
    if (g > 0xf80u) g = 0xf80u;
    if (g <= 0x200u)      g &= ~0x0fu; // 1/16 step
    else if (g <= 0x400u) g &= ~0x1fu; // 1/8 step
    else if (g <= 0x800u) g &= ~0x3fu; // 1/4 step
    else                  g &= ~0x7fu; // 1/2 step
    if (g < 0x100u) g = 0x100u;
    if (g > 0xf80u) g = 0xf80u;
    return g;
}

template<class Ops> class SmartSens {
    Ops &io;
    const BoardSensor &board;
    Sensor sensor;
    unsigned rails = 0;
    bool clock = false, resetOwned = false, powered = false, streaming = false, configured = false;

    Rail rail(unsigned n) const {
        return n == 0 ? Rail::dovdd : n == 1 ? (sensor == Sensor::rear ? Rail::rearDvdd : Rail::frontDvdd) : Rail::avdd;
    }

    template<size_t N> bool table(const Register (&entries)[N], size_t start = 0) {
        for (size_t i = start; i < N; ++i)
            if (!io.write(board.address, entries[i].address, 1, entries[i].value)) return false;
        return true;
    }

public:
    SmartSens(Ops &ops, const BoardSensor &b, Sensor s): io(ops), board(b), sensor(s) {}

    bool vote(Rail r, bool on) { return shared(r) && !on ? true : io.vote(r, on); }

    bool powerOn() {
        if (powered || rails || clock || resetOwned) return false;
        if (!vote(sensor == Sensor::rear ? Rail::phyRear : Rail::phyFront, true) || !vote(Rail::phyPll, true))
            return false;
        resetOwned = true;
        if (!io.reset(board, false)) { powerOff(); return false; }
        for (unsigned i = 0; i != 3; ++i) {
            ++rails;
            if (!vote(rail(i), true)) { powerOff(); return false; }
            io.delay(1500);
        }
        clock = true;
        if (!io.mclk(board.mclk, board.mclkHz, true)) { powerOff(); return false; }
        io.delay(sensor == Sensor::front ? 10000 : 1500);
        return true;
    }

    bool identify() {
        if (!clock || powered) return false;
        if (!io.reset(board, true)) { powerOff(); return false; }
        io.delay(12000);
        uint32_t id = 0;
        if (!io.read(board.address, idReg(sensor), 2, id) || id != chipId(sensor)) {
            powerOff();
            return false;
        }
        powered = true;
        return true;
    }

    bool controls(unsigned exposure, unsigned gain) {
        const Mode m = mode(sensor, true);
        if (sensor == Sensor::rear) {
            if (!powered || exposure < 4u || exposure > m.vts - 8u || gain < 1024u || gain > 15872u)
                return false;
            const unsigned regGain = ov13b10RegGain(gain);
            const unsigned c9 = regGain < 0x180u ? 0x64u : 0x60u;
            const unsigned r3822 = (exposure >> 3) >= 0xfffu ? 0x04u : 0x14u;
            return io.write(board.address, 0x37c9, 1, c9) &&
                   io.write(board.address, 0x3822, 1, r3822) &&
                   io.write(board.address, 0x3500, 3, exposure) &&
                   io.write(board.address, 0x3508, 2, regGain);
        }
        if (!powered || exposure < 4u || exposure > m.vts - 16u || gain < 1024u || gain > 16384u)
            return false;
        return io.write(board.address, 0x0202, 2, exposure) &&
               io.write(board.address, 0x0204, 2, gain);
    }

    bool configure(bool bin = true) {
        if (!powered || streaming) return false;
        configured = false;
        const Mode m = mode(sensor, bin);
        if (sensor == Sensor::rear) {
            if (!io.write(board.address, 0x0103, 1, 1)) return false;
            io.delay(11000);
            const size_t skip = (ov13b10_init[0].address == 0x0103 && ov13b10_init[0].value == 0x01) ? 1u : 0u;
            bool ok = table(ov13b10_init, skip) && table(ov13b10_mode_full);
            if (ok && bin) ok = table(ov13b10_binning);
            configured = ok &&
                         io.write(board.address, 0x380c, 2, m.hts) &&
                         io.write(board.address, 0x380e, 2, m.vts) &&
                         controls(1000, 1024);
            return configured;
        }
        bool ok = table(gc08a8_init) && table(gc08a8_mode_full);
        configured = ok &&
                     io.write(board.address, 0x0340, 2, m.vts) &&
                     controls(1000, 1024);
        return configured;
    }

    bool start() {
        if (!powered || !configured || streaming) return false;
        streaming = true;
        return io.write(board.address, 0x0100, 1, 1);
    }

    bool stop() {
        if (!streaming) return true;
        if (!io.write(board.address, 0x0100, 1, 0)) return false;
        streaming = false;
        return true;
    }

    void resetAsserted() { streaming = configured = false; }

    bool powerOff() {
        bool ok = true;
        if (streaming) { ok = io.write(board.address, 0x0100, 1, 0); streaming = false; }
        if (clock) { ok = io.mclk(board.mclk, board.mclkHz, false) && ok; clock = false; io.delay(5500); }
        if (resetOwned) { ok = io.reset(board, false) && ok; resetOwned = false; io.delay(1500); }
        while (rails) { ok = vote(rail(--rails), false) && ok; io.delay(1500); }
        powered = configured = false;
        return ok;
    }
};

}  // namespace erhaicamera
