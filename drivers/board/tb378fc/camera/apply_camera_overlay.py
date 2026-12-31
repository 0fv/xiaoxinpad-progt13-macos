#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Overlay TB378FC (OV13B10 rear + GC08A8 front + GT9772B lens) onto upstream drivers/soc/camera/."""
from pathlib import Path
import shutil
import sys


def patch_once(path: Path, old: str, new: str, label: str) -> None:
    text = path.read_text()
    if new in text:
        return
    if text.count(old) != 1:
        raise RuntimeError(f"{path.name}: expected 1 occurrence for {label}, found {text.count(old)}")
    path.write_text(text.replace(old, new, 1))


def apply(cam_dir: Path, board_cam_dir: Path) -> None:
    # 1. Replace sensor implementation, register tables, and lens shading tables
    shutil.copyfile(board_cam_dir / "Tb378fcCameraSensors.h", cam_dir / "SmartSens.h")
    shutil.copyfile(board_cam_dir / "Tb378fcCameraTables.h", cam_dir / "SmartSensTables.h")
    shutil.copyfile(board_cam_dir / "Tb378fcCameraShading.h", cam_dir / "ErhaiCameraShading.h")

    # 2. board-header.py: emit optional rear_cci_master (default 1) and rear_reset_gpio (default 0)
    patch_once(
        cam_dir / "board-header.py",
        "    for name in names:\n"
        "        lines.append(f'#define ERHAI_CAMERA_{name.upper()} {int(c[name])}u')",
        "    for name in names:\n"
        "        lines.append(f'#define ERHAI_CAMERA_{name.upper()} {int(c[name])}u')\n"
        "    lines.append(f'#define ERHAI_CAMERA_REAR_CCI_MASTER {int(c.get(\"rear_cci_master\", 1))}u')\n"
        "    lines.append(f'#define ERHAI_CAMERA_REAR_RESET_GPIO {int(c.get(\"rear_reset_gpio\", 0))}u')",
        "board-header optional fields",
    )

    # 3. CameraHw.h: rear TLMM reset pin, CCI master 0/1 mask, OV13B10/GC08A8 metadata & exposure facts
    hw = cam_dir / "CameraHw.h"
    patch_once(
        hw,
        ' {"front-reset", ERHAI_CAMERA_FRONT_RESET_GPIO, PinRole::reset, 0, 2, 0},\n'
        '};\n'
        'constexpr unsigned kPinCount = sizeof kPins / sizeof kPins[0];\n'
        'enum : unsigned { kPinCciSda, kPinCciScl, kPinRearMclk, kPinFrontSda, kPinFrontScl, kPinFrontMclk, kPinFrontReset };',
        ' {"front-reset", ERHAI_CAMERA_FRONT_RESET_GPIO, PinRole::reset, 0, 2, 0},\n'
        '#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n'
        ' {"rear-reset", ERHAI_CAMERA_REAR_RESET_GPIO, PinRole::reset, 0, 2, 0},\n'
        '#endif\n'
        '};\n'
        'constexpr unsigned kPinCount = sizeof kPins / sizeof kPins[0];\n'
        'enum : unsigned { kPinCciSda, kPinCciScl, kPinRearMclk, kPinFrontSda, kPinFrontScl, kPinFrontMclk, kPinFrontReset\n'
        '#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n'
        ', kPinRearReset\n'
        '#endif\n'
        '};',
        "CameraHw kPins rear-reset",
    )
    patch_once(
        hw,
        "constexpr uint32_t kCciResetAll = 0x0f73f3f7, kCciResetM1 = 0x0003f001;",
        "constexpr uint32_t kCciResetAll = 0x0f73f3f7, kCciResetM0 = 0x000003f1, kCciResetM1 = 0x0003f001;\n"
        "constexpr uint32_t cciResetMask(unsigned m) { return m ? kCciResetM1 : kCciResetM0; }",
        "CameraHw cciResetMask",
    )
    patch_once(
        hw,
        "constexpr unsigned kCciMaster = 1;",
        "constexpr unsigned kCciMaster = ERHAI_CAMERA_REAR_CCI_MASTER;",
        "CameraHw kCciMaster",
    )
    patch_once(
        hw,
        ' {"rear", "SC1300CS", ERHAI_CAMERA_REAR_ADDRESS, 0x3107, 0xc658, 1, 0, ERHAI_CAMERA_REAR_MCLK, ERHAI_CAMERA_MCLK_HZ, ERHAI_CAMERA_REAR_PHY, ERHAI_CAMERA_LANES, ERHAI_CAMERA_REAR_LINK_HZ},\n'
        ' {"front", "SC820CS", ERHAI_CAMERA_FRONT_ADDRESS, 0x3107, 0xd154, 1, 0, ERHAI_CAMERA_FRONT_MCLK, ERHAI_CAMERA_MCLK_HZ, ERHAI_CAMERA_FRONT_PHY, ERHAI_CAMERA_LANES, ERHAI_CAMERA_FRONT_LINK_HZ},',
        ' {"rear", "OV13B10", ERHAI_CAMERA_REAR_ADDRESS, 0x300b, 0x0d42, 1, 0, ERHAI_CAMERA_REAR_MCLK, ERHAI_CAMERA_MCLK_HZ, ERHAI_CAMERA_REAR_PHY, ERHAI_CAMERA_LANES, ERHAI_CAMERA_REAR_LINK_HZ},\n'
        ' {"front", "GC08A8", ERHAI_CAMERA_FRONT_ADDRESS, 0x03f0, 0x08a8, 1, 0, ERHAI_CAMERA_FRONT_MCLK, ERHAI_CAMERA_MCLK_HZ, ERHAI_CAMERA_FRONT_PHY, ERHAI_CAMERA_LANES, ERHAI_CAMERA_FRONT_LINK_HZ},',
        "CameraHw kSensors",
    )
    patch_once(
        hw,
        " {ERHAI_CAMERA_REAR_ADDRESS,ERHAI_CAMERA_REAR_MCLK,ERHAI_CAMERA_MCLK_HZ,ERHAI_CAMERA_REAR_PHY,ERHAI_CAMERA_REAR_LINK_HZ,ERHAI_CAMERA_LANES,ERHAI_CAMERA_REAR_SDA,ERHAI_CAMERA_REAR_SCL,0,ERHAI_CAMERA_REAR_RESET_PPID},",
        " {ERHAI_CAMERA_REAR_ADDRESS,ERHAI_CAMERA_REAR_MCLK,ERHAI_CAMERA_MCLK_HZ,ERHAI_CAMERA_REAR_PHY,ERHAI_CAMERA_REAR_LINK_HZ,ERHAI_CAMERA_LANES,ERHAI_CAMERA_REAR_SDA,ERHAI_CAMERA_REAR_SCL,ERHAI_CAMERA_REAR_RESET_GPIO,ERHAI_CAMERA_REAR_RESET_PPID},",
        "CameraHw kSensorBoards rear reset gpio",
    )
    patch_once(
        hw,
        "constexpr unsigned kRearL3Width = 2104, kRearL3Height = 1560, kFrontL3Width = 1632, kFrontL3Height = 1224;",
        "constexpr unsigned kRearL3Width = 2104, kRearL3Height = 1560, kFrontL3Width = 3264, kFrontL3Height = 2448;",
        "CameraHw L3 dimensions",
    )
    patch_once(
        hw,
        "constexpr ExposureFacts kRearExposure = {0x3e00, 3, 4, 5, 1000, 0x3e09, 1, 1024, 16384, 1024, 1024};\n"
        "constexpr ExposureFacts kFrontExposure = {0x3e00, 3, 2, 4, 1000, 0x3e08, 1, 1024, 16384, 1024, 1024};",
        "constexpr ExposureFacts kRearExposure = {0x3500, 3, 4, 8, 1000, 0x3508, 2, 1024, 15872, 1024, 1024};\n"
        "constexpr ExposureFacts kFrontExposure = {0x0202, 2, 4, 16, 1000, 0x0204, 2, 1024, 16384, 1024, 1024};",
        "CameraHw exposure facts",
    )

    # 4. CciMaster.h: reset active master (m0 or m1) instead of hardcoded M1
    patch_once(
        cam_dir / "CciMaster.h",
        'io_.wr(io_.ctx, kCciResetCmd, kCciResetM1, "CCI RESET_CMD: master 1");',
        'io_.wr(io_.ctx, kCciResetCmd, cciResetMask(m), "CCI RESET_CMD: active master");',
        "CciMaster recover reset mask",
    )

    # 5. CameraPower.h: allowlist board MCLKs, 19.2 MHz XO MCLK path, TLMM rear reset, dynamic idReg log
    pw = cam_dir / "CameraPower.h"
    patch_once(
        pw,
        '    r_.bus = rear_ ? (opt.rearCci ? "CCI0 master 1" : "software I2C gpio115/116") : "software I2C gpio4/5";',
        '    r_.bus = rear_ ? (opt.rearCci ? (kCciMaster ? "CCI0 master 1" : "CCI0 master 0") : "software I2C rear") : "software I2C front";',
        "CameraPower bus label",
    )
    patch_once(
        pw,
        '    if (rear_) {\n'
        '      if (sensorConstructed_) {\n'
        '        if (ops.rearReset(false)) device().resetAsserted();\n'
        '        else ++r_.offWarnings;\n'
        '      }\n'
        '    } else if (u_.pin[kPinFrontReset]) {',
        '    if (rear_) {\n'
        '#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n'
        '      if (u_.pin[kPinRearReset]) {\n'
        '        if (pinLevel(kPinRearReset, false, "rear reset asserted") && sensorConstructed_) device().resetAsserted();\n'
        '      }\n'
        '#else\n'
        '      if (sensorConstructed_) {\n'
        '        if (ops.rearReset(false)) device().resetAsserted();\n'
        '        else ++r_.offWarnings;\n'
        '      }\n'
        '#endif\n'
        '    } else if (u_.pin[kPinFrontReset]) {',
        "CameraPower assertReset TLMM",
    )
    patch_once(
        pw,
        "    const unsigned mclks[2] = {1, 4};",
        "    const unsigned mclks[2] = {ERHAI_CAMERA_REAR_MCLK, ERHAI_CAMERA_FRONT_MCLK};",
        "CameraPower writable mclks",
    )
    patch_once(
        pw,
        '    if (!pllOn()) return fail(step, Failure::pll);\n'
        '    // 24 MHz = 960 MHz / 10 x 1/4: source 3, half divider 19, dual-edge M/N with M 1, N 4 (N reg ~(N - M), D reg ~clamp(N, M, 2 (N - M))).\n'
        '    const uint32_t m = 1, nn = 4, mask = 0xff, nReg = ~(nn - m) & mask, dReg = ~nn & mask;\n'
        '    u_.mclkRcg = true;\n'
        '    if (!rcgSet(rcg, 19u | 3u << 8 | 2u << 12, true, m, nReg, dReg, "MCLK RCG CFG: PLL0 / 10, M/N 1/4 (24 MHz)"))\n'
        '      return fail(step, Failure::rcg);\n'
        '    r_.mclkHz = 24000000;',
        '    if (f_->mclkHz == kXoHz) {\n'
        '      u_.mclkRcg = true;\n'
        '      if (!rcgSet(rcg, kRcgCfgXo, false, 0, 0, 0, "MCLK RCG CFG: XO / 1 (19.2 MHz)"))\n'
        '        return fail(step, Failure::rcg);\n'
        '      r_.mclkHz = uint32_t(kXoHz);\n'
        '    } else {\n'
        '      if (!pllOn()) return fail(step, Failure::pll);\n'
        '      const uint32_t m = 1, nn = 4, mask = 0xff, nReg = ~(nn - m) & mask, dReg = ~nn & mask;\n'
        '      u_.mclkRcg = true;\n'
        '      if (!rcgSet(rcg, 19u | 3u << 8 | 2u << 12, true, m, nReg, dReg, "MCLK RCG CFG: PLL0 / 10, M/N 1/4 (24 MHz)"))\n'
        '        return fail(step, Failure::rcg);\n'
        '      r_.mclkHz = 24000000;\n'
        '    }',
        "CameraPower mclkOn 19.2 MHz XO",
    )
    patch_once(
        pw,
        '      if (viaCci()) busNote("sensor", 0x3107, r_.cci);',
        '      if (viaCci()) busNote("sensor", f_->idReg, r_.cci);',
        "CameraPower idReg log",
    )
    patch_once(
        pw,
        "    if (!rear_) pinRestore(kPinFrontReset);",
        "#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n"
        "    if (rear_) pinRestore(kPinRearReset);\n"
        "    else pinRestore(kPinFrontReset);\n"
        "#else\n"
        "    if (!rear_) pinRestore(kPinFrontReset);\n"
        "#endif",
        "CameraPower powerDown restore rear reset",
    )
    patch_once(
        pw,
        '      const bool ok = s.rear_ ? s.ops.rearReset(high) : !s.u_.pin[kPinFrontReset] ?\n'
        '          s.pinOut(kPinFrontReset, high, "front reset") : s.pinLevel(kPinFrontReset, high, "front reset");',
        '#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n'
        '      const unsigned rpin = s.rear_ ? kPinRearReset : kPinFrontReset;\n'
        '      const char *rname = s.rear_ ? "rear reset" : "front reset";\n'
        '      const bool ok = !s.u_.pin[rpin] ? s.pinOut(rpin, high, rname) : s.pinLevel(rpin, high, rname);\n'
        '#else\n'
        '      const bool ok = s.rear_ ? s.ops.rearReset(high) : !s.u_.pin[kPinFrontReset] ?\n'
        '          s.pinOut(kPinFrontReset, high, "front reset") : s.pinLevel(kPinFrontReset, high, "front reset");\n'
        '#endif',
        "CameraPower Adapter::reset TLMM",
    )

    # 6. CameraSurvey.h: check rear reset pin when TLMM-driven
    patch_once(
        cam_dir / "CameraSurvey.h",
        '  if (!rear && pinDrivenHigh(s.pins[kPinFrontReset].cfg, s.pins[kPinFrontReset].io)) return "sensor reset already released";',
        '#if ERHAI_CAMERA_REAR_RESET_PPID == 0\n'
        '  if (rear && pinDrivenHigh(s.pins[kPinRearReset].cfg, s.pins[kPinRearReset].io)) return "sensor reset already released";\n'
        '#endif\n'
        '  if (!rear && pinDrivenHigh(s.pins[kPinFrontReset].cfg, s.pins[kPinFrontReset].io)) return "sensor reset already released";',
        "CameraSurvey rear reset check",
    )

    # 7. CameraTables.h: OV13B10 + GC08A8 mode table
    patch_once(
        cam_dir / "CameraTables.h",
        'static constexpr CameraTableMode kCameraTableModes[] = {\n'
        ' {"sc1300cs","2104x1560",2104,1560,1250,3200,1000,5},\n'
        ' {"sc1300cs","4160x3120",4160,3120,1250,3200,1000,5},\n'
        ' {"sc820cs","1632x1224",1632,1224,1760,2500,2500,4},\n'
        ' {"sc820cs","3264x2448",3264,2448,1760,2500,2500,4},\n'
        '};',
        'static constexpr CameraTableMode kCameraTableModes[] = {\n'
        ' {"ov13b10","2104x1560",2104,1560,1176,3196,1000,8},\n'
        ' {"ov13b10","4208x3120",4208,3120,1176,3196,1000,8},\n'
        ' {"gc08a8","3264x2448",3264,2448,3652,2548,1000,16},\n'
        '};',
        "CameraTables modes",
    )

    # 8. LensMotor.h: GT9772B init sequence (TB378FC rear actuator, I2C 0x0c, position reg 0x03)
    patch_once(
        cam_dir / "LensMotor.h",
        "constexpr uint8_t kLensSetup[][2] = {{0xed, 0xab}, {0x06, 0x84}, {0x07, 0x01}, {0x08, 0x6f}};\n"
        "constexpr uint8_t kLensPosition = 0x03;\n"
        "constexpr unsigned kLensMax = 1023;\n"
        "constexpr unsigned kLensMoveUs = 11000;                       // AW86017 data sheet, registers 0x06 to 0x08: 0.75 x 14.28 ms\n"
        "constexpr unsigned kLensPowerUs = 10000;                      // actuatorDriver's power-up: the I/O supply 1 ms, the motor's 10 ms\n"
        "constexpr unsigned kLensSetupUs = 100;                        // actuatorDriver's wait after each word",
        "// GT9772B (gt9772b_txd) init sequence from TB378FC com.qti.sensormodule.ov13b10_txd_rear.bin\n"
        "constexpr uint8_t kLensSetup[][2] = {{0x02, 0x00}, {0x0b, 0x50}, {0x02, 0x02}, {0x06, 0x00}, {0x07, 0x08}};\n"
        "constexpr uint8_t kLensPosition = 0x03;\n"
        "constexpr unsigned kLensMax = 1023;\n"
        "constexpr unsigned kLensMoveUs = 11000;\n"
        "constexpr unsigned kLensPowerUs = 10000;\n"
        "constexpr unsigned kLensSetupUs = 5000;",
        "LensMotor GT9772B setup",
    )

    # 9. ErhaiCameraIsp.h: TB378FC lineNs, outside=0, luxCount from sizeof()
    patch_once(
        cam_dir / "ErhaiCameraIsp.h",
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraRear (1) */\n"
        "       {kErhaiShadingRear, NULL, kErhaiShadingRearLux, 8u, 1e9f / 30.0f / 3200.0f, 12.0f / 2104.0f}},\n"
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraFront (2) */\n"
        "       {kErhaiShadingFront, kErhaiShadingFrontWarm, kErhaiShadingFrontLux, 4u, 1e9f / 30.0f / 2500.0f, 0.0f}},",
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraRear (1) */\n"
        "       {kErhaiShadingRear, NULL, kErhaiShadingRearLux,\n"
        "        (uint32_t)(sizeof(kErhaiShadingRearLux) / sizeof(kErhaiShadingRearLux[0])),\n"
        "        1e9f / 30.0f / 3196.0f, 0.0f}},\n"
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraFront (2) */\n"
        "       {kErhaiShadingFront, kErhaiShadingFrontWarm, kErhaiShadingFrontLux,\n"
        "        (uint32_t)(sizeof(kErhaiShadingFrontLux) / sizeof(kErhaiShadingFrontLux[0])),\n"
        "        1e9f / 30.0f / 2548.0f, 0.0f}},",
        "ErhaiCameraIsp TB378FC shading params",
    )


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(f"Usage: {sys.argv[0]} <erhai/drivers/soc/camera> <board-repo/drivers/board/tb378fc/camera>")
    apply(Path(sys.argv[1]), Path(sys.argv[2]))
    print("Applied TB378FC camera overlay successfully.")
