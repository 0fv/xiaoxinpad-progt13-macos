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


def apply_preview(app: Path) -> None:
    """Retain the tested manual focus control and rear-only edge correction."""
    def edit(name: str, changes) -> None:
        for old, new in changes:
            patch_once(app / name, old, new, name + " preview")

    edit("CameraClient.h", [("- (BOOL)open;", "- (void)refocus;\n- (BOOL)open;")])
    edit("CameraClient.m", [
    ("- (NSBitmapImageRep *)frame {", """- (void)refocus { _focus = (ErhaiFocus){0}; }
- (NSBitmapImageRep *)frame {"""),
    ("            CFDataRef data = ", """            // Suppress narrow magenta excess across steep green-channel edges.
            if (f.sensor == kSm8750CameraRear) {
                for (unsigned y=1; y+1<h; ++y) for (unsigned x=1; x+1<w; ++x) {
                    uint8_t *p = _bgraBuf + 4*(y*w+x);
                    int excess = MIN(p[0],p[2]) - p[1];
                    if (excess <= 12) continue;
                    int dx = abs(p[-3]-p[5]), dy = abs(p[1-4*(int)w]-p[1+4*w]);
                    int trim = (excess-8)*MIN(96,MAX(0,MAX(dx,dy)-40))/128;
                    p[0] -= trim;
                    p[2] -= trim;
                }
            }
            CFDataRef data = """)])
    edit("App.m", [
    ("    atomic_uint _generation;", """    atomic_uint _generation, _manual;
    NSSlider *_slider;
    NSButton *_autoButton;"""),
    ("    NSMenu *menu=", """    _status.frame=NSMakeRect(298,14,300,24);
    _status.autoresizingMask=NSViewNotSizable;
    _window.minSize=NSMakeSize(954,450);
    _autoButton=[NSButton buttonWithTitle:@"Auto AF" target:self action:@selector(refocus:)];
    _autoButton.frame=NSMakeRect(604,11,92,28);
    [_window.contentView addSubview:_autoButton];
    _slider=[NSSlider sliderWithValue:250 minValue:165 maxValue:729 target:self action:@selector(manual:)];
    _slider.frame=NSMakeRect(706,12,228,26);
    _slider.continuous=YES;
    _slider.toolTip=@"Manual focus: far (left) to near (right)";
    [_window.contentView addSubview:_slider];
    NSMenu *menu="""),
    ("- (void)switchCamera:(id)sender {", """- (void)manual:(id)sender {
    atomic_store(&_manual,(unsigned)_slider.integerValue);
}
- (void)refocus:(id)sender {
    atomic_store(&_manual,1);
}
- (void)switchCamera:(id)sender {"""),
    ("    _latest=nil;", """    _slider.enabled=_autoButton.enabled=(sensor==1);
    atomic_store(&_manual,0);
    _latest=nil;"""),
    ("            BOOL previewShown=NO;", "            unsigned previous=0;"),
    ("                    NSBitmapImageRep *frame=", """                    if (sensor==1) {
                        unsigned mode=atomic_load(&self->_manual);
                        if (mode==1) {
                            unsigned one=1;
                            atomic_compare_exchange_strong(&self->_manual,&one,0);
                            [client refocus]; mode=0;
                        }
                        client.fixedLens=mode>1;
                        if (mode>1 && mode!=previous) {
                            Sm8750CameraLiveLensState state={0};
                            if ([client lens:mode state:&state]) previous=mode;
                        } else if (!mode) previous=0;
                    }
                    NSBitmapImageRep *frame="""),
    ("""                    const BOOL updateStatus=!previewShown;
                    previewShown=YES;""", """                    Sm8750CameraLiveLensState l={0};
                    NSString *status=@"Front";
                    if(sensor==1 && [client lens:kSm8750CameraLensKeep state:&l])
                        status=[NSString stringWithFormat:@"%@ %u   pos %u   moves %u   scan %u",
                            client.fixedLens ? @"MF" : @"AF",l.state,l.position,l.moves,client.focus->scans];"""),
    ('if (updateStatus) self->_status.stringValue=@"Preview";', """self->_status.stringValue=status;
                        if(sensor==1 && !atomic_load(&self->_manual)) self->_slider.integerValue=l.position;""")])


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

    # Keep the single-frame limit; size the live window and its L3 tables
    # for two full GC08A8 frames. The allocator only wires the selected arena.
    patch_once(cam_dir / "CameraSmmuWindow.h",
               "// The largest arena of a mode, the rear sensor's 4160x3120 RAW10 frame and its guard (CameraStream.h checks every mode against it).\n"
               "constexpr uint32_t kMaxCameraArenaBytes = 16u << 20;",
               "constexpr uint32_t kMaxSingleArenaBytes = 16u << 20;  // OV13B10 4208x3120 plus guard\n"
               "constexpr uint32_t kMaxCameraArenaBytes = 20u << 20;  // GC08A8 live pair plus guards",
               "GC08A8 double-buffer DMA window")
    stream = cam_dir / "CameraStream.h"
    patch_once(stream, "limit = kMaxCameraArenaBytes, guard", "limit = kMaxSingleArenaBytes, guard",
               "single frame limit")
    patch_once(stream, "f.arena == kMaxCameraArenaBytes", "f.arena == kMaxSingleArenaBytes",
               "largest single frame")
    patch_once(stream, "kMaxCameraArenaBytes is not the largest camera mode's arena",
               "kMaxSingleArenaBytes must match the largest single-frame arena", "single arena assertion")
    patch_once(stream, "inline bool pairLayout(", "constexpr bool pairLayout(", "constexpr pair layout")
    patch_once(stream, "  FrameLayout f;\n  if (!frameLayout(width, height, f))",
               "  FrameLayout f{};\n  if (!frameLayout(width, height, f))", "initialize pair layout")
    patch_once(stream, "// One frame's statistics:",
               """constexpr bool gc08a8LivePairFits()
{
  PairLayout p{};
  return pairLayout(3264, 2448, p) && p.arena == kMaxCameraArenaBytes;
}
static_assert(gc08a8LivePairFits(), "GC08A8 must fit two guarded RAW10 buffers");

// One frame's statistics:""", "front pair compile-time check")
    patch_once(stream, "a pair takes no more than the largest frame,\n// so a full readout has one target.",
               "the front full readout fits a pair; rear full readout stays single.", "pair layout notes")
    patch_once(stream, "Live with two targets (binning): A and B with their guards in the same window; full readout does not fit (single).",
               "Live preview uses two guarded targets where the mode fits.", "live target notes")

    # Both Lenovo modes store HTS in a and VTS in b. Live preview and
    # exposure limits must select the same timing as sensor configuration.
    stream = cam_dir / "CameraStream.h"
    patch_once(stream, 'mode_ = tableMode(rear_ ? "sc1300cs" : "sc820cs", r_.width, r_.height);',
               'mode_ = tb378fcMode(rear_, r_.width, r_.height);', "live mode selection")
    patch_once(stream, '// Bytes as hex digits',
               'inline const CameraTableMode *tb378fcMode(bool rear, unsigned w, unsigned h)\n'
               '{ return tableMode(rear ? "ov13b10" : "gc08a8", w, h); }\n\n'
               '// Bytes as hex digits', "Lenovo mode lookup")
    for suffix in (" : 0;", " - xf().eMargin"):
        patch_once(stream, "mode_ ? (rear_ ? mode_->b : mode_->c)" + suffix,
                   "mode_ ? mode_->b" + suffix, "Lenovo VTS " + suffix)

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

    # GT9772B module calibration at offset 0x40 contains big-endian words.
    patch_once(
        cam_dir / "ErhaiCameraFocus.h",
        "const uint32_t near = lens->stored[0] | (uint32_t)lens->stored[1] << 8, far = lens->stored[2] | (uint32_t)lens->stored[3] << 8;",
        "const uint32_t near = (uint32_t)lens->stored[0] << 8 | lens->stored[1], far = (uint32_t)lens->stored[2] << 8 | lens->stored[3];",
        "GT9772B big-endian AF calibration",
    )

    # Cover the wider calibrated travel with smaller steps. Retain one
    # step past infinity and two past near, including the fine-scan margin.
    focus = cam_dir / "ErhaiCameraFocus.h"
    patch_once(focus, "kErhaiFocusCoarseSteps = 9", "kErhaiFocusCoarseSteps = 12",
               "GT9772B coarse sample count")
    patch_once(focus, "(near - far) / 5u", "(near - far) / 8u",
               "GT9772B coarse step")

    # The GC08A8 uses the opposite red/blue order to the OV13B10.
    patch_once(
        cam_dir / "CameraLease.h",
        "bytes/height,kSensorBayer,64,",
        "bytes/height,sensor == kSm8750CameraFront ? kSm8750CameraRGGB : kSensorBayer,64,",
        "GC08A8 native RGGB frame metadata",
    )

    # Neutralize magenta where green approaches RAW clipping. Keep the
    # front sensor and the ordinary midtone colour response unchanged.
    isp = cam_dir / "ErhaiCameraIsp.h"
    patch_once(isp, "// Apply AWB scaling, highlight pre-clamp",
               """static inline void tb378fcHighlight(uint32_t width, uint32_t height, uint32_t green,
                                     int32_t *r, int32_t *g, int32_t *b)
{
  if (width != 2104 || height != 1560 || green <= 600) return;
  const int32_t weight = green >= 920 ? 320 : (int32_t)green - 600;
  const int32_t common = (*r < *b ? *r : *b) - *g;
  if (common <= 0) return;
  const int32_t lift = (common * weight + 160) / 320;
  *g += lift;
  if (green >= 920) {
    *r = *g;
    *b = *g;
  } else {
    *r -= ((*r - *g) * weight + 160) / 320;
    *b -= ((*b - *g) * weight + 160) / 320;
  }
}

// Apply AWB scaling, highlight pre-clamp""", "rear highlight correction")
    patch_once(isp, "static inline void erhaiIspShadePixelCcm(uint32_t lr,",
               "static inline void tb378fcShade(uint32_t width, uint32_t height, uint32_t lr,", "sensor-aware CCM")
    patch_once(isp, "  if (ab > 4095) ab = 4095;",
               "  if (ab > 4095) ab = 4095;\n  tb378fcHighlight(width, height, lg, &ar, &ag, &ab);", "highlight guard")
    patch_once(isp, "static inline void erhaiIspShadePixel(uint32_t lr,",
               """static inline void erhaiIspShadePixelCcm(uint32_t lr, uint32_t lg, uint32_t lb,
    uint32_t mr, uint32_t mg, uint32_t mb, const ErhaiIspCcm *ccm, const uint8_t *lut,
    uint8_t *r, uint8_t *g, uint8_t *b)
{
  tb378fcShade(0, 0, lr, lg, lb, mr, mg, mb, ccm, lut, r, g, b);
}

static inline void erhaiIspShadePixel(uint32_t lr,""", "preserve generic CCM interface")
    old = "erhaiIspShadePixelCcm(lr, lg, lb, mulR, mulG, mulB, &ccm, lut, &r8, &g8, &b8);"
    new = "tb378fcShade(job->srcW, job->srcH, lr, lg, lb, mulR, mulG, mulB, &ccm, lut, &r8, &g8, &b8);"
    text = isp.read_text()
    if text.count(new) != 2:
        if text.count(old) != 2:
            raise RuntimeError("expected BGRA and 420v paths")
        isp.write_text(text.replace(old, new))

    # 9. ErhaiCameraIsp.h: TB378FC lineNs, outside=0, luxCount from sizeof()
    patch_once(
        cam_dir / "ErhaiCameraIsp.h",
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraRear (1) */\n"
        "       {kErhaiShadingRear, NULL, kErhaiShadingRearLux, 8u, 1e9f / 30.0f / 3200.0f, 12.0f / 2104.0f}},\n"
        "      {1, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraFront (2) */\n"
        "       {kErhaiShadingFront, kErhaiShadingFrontWarm, kErhaiShadingFrontLux, 4u, 1e9f / 30.0f / 2500.0f, 0.0f}},",
        "      {0, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraRear (1) */\n"
        "       {kErhaiShadingRear, NULL, kErhaiShadingRearLux,\n"
        "        (uint32_t)(sizeof(kErhaiShadingRearLux) / sizeof(kErhaiShadingRearLux[0])),\n"
        "        1e9f / 30.0f / 3196.0f, 0.0f}},\n"
        "      {0, ERHAI_ISP_DEFAULT_CCM, /* kSm8750CameraFront (2) */\n"
        "       {kErhaiShadingFront, kErhaiShadingFrontWarm, kErhaiShadingFrontLux,\n"
        "        (uint32_t)(sizeof(kErhaiShadingFrontLux) / sizeof(kErhaiShadingFrontLux[0])),\n"
        "        1e9f / 30.0f / 2548.0f, 0.0f}},",
        "ErhaiCameraIsp TB378FC shading params",
    )

    # Some host tests stage only drivers/soc/camera.
    if cam_dir.parts[-3:] == ("drivers", "soc", "camera"):
        app = cam_dir.resolve().parents[2] / "userland/camera"
        if app.is_dir():
            apply_preview(app)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(f"Usage: {sys.argv[0]} <erhai/drivers/soc/camera> <board-repo/drivers/board/tb378fc/camera>")
    apply(Path(sys.argv[1]), Path(sys.argv[2]))
    print("Applied TB378FC camera overlay successfully.")
