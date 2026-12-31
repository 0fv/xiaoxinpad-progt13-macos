// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host unit tests for TB378FC camera driver (OV13B10 rear + GC08A8 front + GT9772B lens).
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <map>
#include <vector>

#include "CameraHw.h"
#include "CameraPower.h"
#include "CameraStream.h"
#include "ErhaiCameraIsp.h"

using namespace sm8750camera;

namespace {

struct MockSensorOps {
    std::vector<std::pair<erhaicamera::Rail, bool>> railLog;
    std::vector<std::pair<uint16_t, uint32_t>> writes;
    std::map<uint16_t, uint32_t> regs;
    bool resetState = false;
    bool mclkState = false;
    unsigned mclkIdx = 99;
    unsigned mclkHz = 0;
    unsigned totalDelayUs = 0;

    bool vote(erhaicamera::Rail r, bool on) {
        railLog.push_back({r, on});
        return true;
    }
    bool reset(const erhaicamera::BoardSensor &, bool high) {
        resetState = high;
        return true;
    }
    bool mclk(unsigned idx, unsigned hz, bool on) {
        mclkIdx = idx;
        mclkHz = hz;
        mclkState = on;
        return true;
    }
    void delay(unsigned us) { totalDelayUs += us; }
    bool read(unsigned, unsigned reg, unsigned bytes, uint32_t &val) {
        if (bytes == 2 && regs.count(uint16_t(reg))) {
            val = regs[uint16_t(reg)];
            return true;
        }
        return false;
    }
    bool write(unsigned, unsigned reg, unsigned, unsigned val) {
        writes.push_back({uint16_t(reg), val});
        regs[uint16_t(reg)] = val;
        return true;
    }
};

void testOv13b10() {
    MockSensorOps io;
    io.regs[0x300b] = 0x0d42;
    erhaicamera::SmartSens<MockSensorOps> cam(io, kSensorBoards[0], erhaicamera::Sensor::rear);

    assert(cam.powerOn());
    assert(io.mclkState && io.mclkIdx == 3 && io.mclkHz == 19200000);
    assert(!io.resetState);
    assert(cam.identify());
    assert(io.resetState);

    // Binned 2104x1560 mode
    assert(cam.configure(true));
    assert(io.regs[0x3808] == 0x08 && io.regs[0x3809] == 0x38); // 2104
    assert(io.regs[0x380a] == 0x06 && io.regs[0x380b] == 0x18); // 1560
    assert(io.regs[0x380c] == 1176 && io.regs[0x380e] == 3196);
    assert(io.regs[0x3500] == 1000 && io.regs[0x3508] == 0x100);
    assert(io.regs[0x37c9] == 0x64); // gain 1.0x < 1.5x

    // Gain quantization & 0x37c9 switch above 1.5x
    assert(cam.controls(2000, 2048)); // 2.0x -> 0x200
    assert(io.regs[0x3500] == 2000 && io.regs[0x3508] == 0x200 && io.regs[0x37c9] == 0x60);
    assert(erhaicamera::ov13b10RegGain(1024) == 0x100);
    assert(erhaicamera::ov13b10RegGain(15872) == 0xf80);
    assert(!cam.controls(3, 1024));        // below min exposure
    assert(!cam.controls(3196 - 7, 1024)); // above max exposure
    assert(!cam.controls(1000, 16384));    // above 15.5x max gain

    assert(cam.start());
    assert(io.regs[0x0100] == 1);
    assert(cam.stop());
    assert(io.regs[0x0100] == 0);

    // Full 4208x3120 mode
    assert(cam.configure(false));
    assert(io.regs[0x3808] == 0x10 && io.regs[0x3809] == 0x70); // 4208
    assert(io.regs[0x380a] == 0x0c && io.regs[0x380b] == 0x30); // 3120

    assert(cam.powerOff());
    assert(!io.mclkState && !io.resetState);
    // Shared PHY rails must never be voted off
    for (const auto &[r, on] : io.railLog) {
        if (erhaicamera::shared(r)) assert(on);
    }
    printf("PASS: OV13B10 sensor driver\n");
}

void testGc08a8() {
    MockSensorOps io;
    io.regs[0x03f0] = 0x08a8;
    erhaicamera::SmartSens<MockSensorOps> cam(io, kSensorBoards[1], erhaicamera::Sensor::front);

    assert(cam.powerOn());
    assert(io.mclkState && io.mclkIdx == 4 && io.mclkHz == 19200000);
    assert(io.totalDelayUs >= 10000);
    assert(cam.identify());
    assert(cam.configure(true));
    assert(io.regs[0x0340] == 2548);
    assert(io.regs[0x0202] == 1000 && io.regs[0x0204] == 1024);

    assert(cam.controls(1500, 8192));
    assert(io.regs[0x0202] == 1500 && io.regs[0x0204] == 8192);
    assert(!cam.controls(3, 1024));
    assert(!cam.controls(2548 - 15, 1024));
    assert(!cam.controls(1000, 16385));

    assert(cam.start());
    assert(io.regs[0x0100] == 1);
    assert(cam.stop());
    assert(io.regs[0x0100] == 0);
    assert(cam.powerOff());
    printf("PASS: GC08A8 sensor driver\n");
}

void testGt9772bLens() {
    struct MockLensIo {
        bool powered = false;
        std::vector<std::vector<uint8_t>> writes;
        uint64_t t = 0;
        bool rail(bool on) { powered = on; return true; }
        bool write(const uint8_t *b, unsigned n) {
            writes.emplace_back(b, b + n);
            return true;
        }
        bool stored(uint16_t, uint8_t *out, unsigned n) {
            memset(out, 0, n);
            return true;
        }
        void delay(unsigned us) { t += us; }
        uint64_t nowUs() { return t; }
    };
    MockLensIo lio;
    LensMotor<MockLensIo> motor(lio);
    motor.powerOn();
    motor.start();
    assert(motor.ready());
    assert(motor.move(500));
    assert(motor.position() == 500);
    motor.off();
    assert(!motor.ready());
    printf("PASS: GT9772B lens motor\n");
}

void testBoardAndLayouts() {
    // Verify TB378FC board constants
    static_assert(ERHAI_CAMERA_REAR_ADDRESS == 0x36u);
    static_assert(ERHAI_CAMERA_REAR_CCI_MASTER == 0u);
    static_assert(ERHAI_CAMERA_REAR_SDA == 113u && ERHAI_CAMERA_REAR_SCL == 114u);
    static_assert(ERHAI_CAMERA_REAR_MCLK == 3u && ERHAI_CAMERA_REAR_MCLK_GPIO == 92u);
    static_assert(ERHAI_CAMERA_REAR_RESET_PPID == 0u && ERHAI_CAMERA_REAR_RESET_GPIO == 11u);
    static_assert(ERHAI_CAMERA_REAR_PHY == 5u && ERHAI_CAMERA_REAR_LINK_HZ == 560000000u);
    static_assert(ERHAI_CAMERA_FRONT_ADDRESS == 0x31u);
    static_assert(ERHAI_CAMERA_FRONT_SDA == 117u && ERHAI_CAMERA_FRONT_SCL == 118u);
    static_assert(ERHAI_CAMERA_FRONT_MCLK == 4u && ERHAI_CAMERA_FRONT_MCLK_GPIO == 93u);
    static_assert(ERHAI_CAMERA_FRONT_RESET_GPIO == 7u);
    static_assert(ERHAI_CAMERA_FRONT_PHY == 1u && ERHAI_CAMERA_FRONT_LINK_HZ == 336000000u);
    static_assert(ERHAI_CAMERA_MCLK_HZ == 19200000u && ERHAI_CAMERA_LANES == 4u);
    static_assert(kCciMaster == 0u);
    static_assert(cciResetMask(0) == 0x000003f1u);
    static_assert(kPinCount == 8u); // includes kPinRearReset

    // Verify DMA layouts
    FrameLayout f;
    PairLayout p;
    assert(frameLayout(2104, 1560, f) && pairLayout(2104, 1560, p));
    assert(frameLayout(4208, 3120, f) && f.arena == kMaxCameraArenaBytes && !pairLayout(4208, 3120, p));
    assert(frameLayout(3264, 2448, f) && !pairLayout(3264, 2448, p));

    // Verify ISP shading params
    const ErhaiIspSensorParams *rp = erhaiIspSensorParams(kSm8750CameraRear);
    const ErhaiIspSensorParams *fp = erhaiIspSensorParams(kSm8750CameraFront);
    assert(rp && rp->shading.gains == kErhaiShadingRear && rp->shading.luxCount == 4u);
    assert(fp && fp->shading.gains == kErhaiShadingFront && fp->shading.warm == kErhaiShadingFrontWarm && fp->shading.luxCount == 4u);

    // Verify MCLK3/MCLK4 and GPIO11/GPIO7 allowlist in CameraPower::Session::writable
    struct DummyOps {};
    static DummyOps dops;
    static Session<DummyOps> sess(dops, PowerOptions{});
    assert(sess.writable(kMclkCc + mclkRcg(3)));
    assert(sess.writable(kMclkCc + mclkBranch(3)));
    assert(sess.writable(kMclkCc + mclkRcg(4)));
    assert(sess.writable(kMclkCc + mclkBranch(4)));
    assert(!sess.writable(kMclkCc + mclkBranch(1))); // MCLK1 is NOT TB378FC's
    assert(sess.writable(tlmmCfg(11)) && sess.writable(tlmmIo(11)));
    assert(sess.writable(tlmmCfg(7)) && sess.writable(tlmmIo(7)));
    assert(sess.writable(tlmmCfg(113)) && sess.writable(tlmmCfg(114)));
    assert(sess.writable(tlmmCfg(117)) && sess.writable(tlmmCfg(118)));
    printf("PASS: TB378FC board constants, layouts, ISP shading, and allowlist\n");
}

}  // namespace

int main() {
    testOv13b10();
    testGc08a8();
    testGt9772bLens();
    testBoardAndLayouts();
    printf("ALL TB378FC CAMERA HOST TESTS PASSED\n");
    return 0;
}
