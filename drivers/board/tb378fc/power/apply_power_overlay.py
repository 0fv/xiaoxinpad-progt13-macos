#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Overlay TB378FC QTI/Lenovo autonomous charging and HQ47 input telemetry onto drivers/soc/power/."""
from pathlib import Path
import sys


def patch_once(path: Path, old: str, new: str, label: str) -> None:
    text = path.read_text()
    if new in text:
        return
    count = text.count(old)
    if count != 1:
        raise RuntimeError(f"{path.name}: expected 1 occurrence for {label}, found {count}")
    path.write_text(text.replace(old, new, 1))


def apply(power_dir: Path) -> None:
    # 1. protocol/BatteryBattmgr.h: Lenovo HQ GET opcode and PbmLenovoIbusTotal field
    bm_h = power_dir / "protocol/BatteryBattmgr.h"
    patch_once(
        bm_h,
        "#define PBM_OP_USB_SET 0x33u",
        "#define PBM_OP_USB_SET 0x33u\n#define PBM_OP_LENOVO_HQ_GET 0x60u",
        "PBM_OP_LENOVO_HQ_GET",
    )
    patch_once(
        bm_h,
        "    PbmProbe12, PbmProbe13, PbmChargeLimitMax, PbmAuth, PbmHmac, PbmUsbCid, PbmUsbFastType, PbmUsbPpsStatus, PbmUsbPpsMax,\n    PbmFields",
        "    PbmProbe12, PbmProbe13, PbmChargeLimitMax, PbmAuth, PbmHmac, PbmUsbCid, PbmUsbFastType, PbmUsbPpsStatus, PbmUsbPpsMax,\n    PbmLenovoIbusTotal,\n    PbmFields",
        "PbmLenovoIbusTotal enum entry",
    )

    # 2. protocol/BatteryBattmgr.c: suppress unverified OPLUS fields, add HQ47, refuse all AP writes
    bm_c = power_dir / "protocol/BatteryBattmgr.c"
    for label, old, new in [
        ("PbmChargeEnable", "[PbmChargeEnable] = {PBM_OP_BATTERY_GET, 24, NA, F_LAYOUT},", "[PbmChargeEnable] = {PBM_OP_BATTERY_GET, NA, NA, F_LAYOUT},"),
        ("PbmAuth", "[PbmAuth] = {PBM_OP_BATTERY_GET, 30, NA, F_LAYOUT | F_SLOW},", "[PbmAuth] = {PBM_OP_BATTERY_GET, NA, NA, F_LAYOUT | F_SLOW},"),
        ("PbmHmac", "[PbmHmac] = {PBM_OP_BATTERY_GET, 40, NA, F_LAYOUT | F_SLOW},", "[PbmHmac] = {PBM_OP_BATTERY_GET, NA, NA, F_LAYOUT | F_SLOW},"),
        ("PbmUsbCid", "[PbmUsbCid] = {PBM_OP_USB_GET, 21, NA, F_LAYOUT},", "[PbmUsbCid] = {PBM_OP_USB_GET, NA, NA, F_LAYOUT},"),
        ("PbmUsbFastType", "[PbmUsbFastType] = {PBM_OP_USB_GET, 26, NA, F_LAYOUT},", "[PbmUsbFastType] = {PBM_OP_USB_GET, NA, NA, F_LAYOUT},"),
        ("PbmUsbPpsStatus", "[PbmUsbPpsStatus] = {PBM_OP_USB_GET, 33, NA, F_LAYOUT},", "[PbmUsbPpsStatus] = {PBM_OP_USB_GET, NA, NA, F_LAYOUT},"),
        ("PbmUsbPpsMax", "[PbmUsbPpsMax] = {PBM_OP_USB_GET, 36, NA, F_LAYOUT},\n};", "[PbmUsbPpsMax] = {PBM_OP_USB_GET, NA, NA, F_LAYOUT},\n    [PbmLenovoIbusTotal] = {PBM_OP_LENOVO_HQ_GET, 47, 47, 0},\n};"),
    ]:
        patch_once(bm_c, old, new, label)

    patch_once(
        bm_c,
        "int pagani_bm_set(PbmState *b, uint32_t opcode, uint32_t property, uint32_t value, uint32_t tag)\n{\n    if (!set_allowed(b, opcode, property)) return -2;",
        "int pagani_bm_set(PbmState *b, uint32_t opcode, uint32_t property, uint32_t value, uint32_t tag)\n{\n    (void)b; (void)opcode; (void)property; (void)value; (void)tag;\n    (void)set_allowed;\n    return -2;",
        "pagani_bm_set refuse all writes",
    )

    # 3. BatteryWire.h: accept PBM_OP_LENOVO_HQ_GET replies
    patch_once(
        power_dir / "BatteryWire.h",
        "if (op == PBM_OP_BATTERY_GET || op == PBM_OP_USB_GET)",
        "if (op == PBM_OP_BATTERY_GET || op == PBM_OP_USB_GET || op == PBM_OP_LENOVO_HQ_GET)",
        "BatteryWire accept HQ GET",
    )

    # 4. ChargeModel.h: skip OPLUS cell supervision (autonomous ADSP charging)
    patch_once(
        power_dir / "ChargeModel.h",
        "if (online && !session) supervise(f, now);",
        "if (false && online && !session) supervise(f, now);",
        "ChargeModel skip supervise",
    )

    # 5. ErhaiPower.cpp: skip unsupported OPLUS ERHAI_READ_PDOS fallback
    patch_once(
        power_dir / "ErhaiPower.cpp",
        "bool verify = c.stage == Sm8750ContractVerify && !c.wire && !c.in_flight && !(c.features & 16u);",
        "bool verify = false;",
        "ErhaiPower disable ERHAI_READ_PDOS",
    )

    # 6. PowerSourceMap.h: prefer Lenovo HQ47 total input current (mA) when valid
    patch_once(
        power_dir / "PowerSourceMap.h",
        "        p.systemVoltageInMv = (pagani_bm_has(&b, PbmUsbVoltage) && v[PbmUsbVoltage] > 0)\n"
        "            ? uint32_t(v[PbmUsbVoltage] / 1000) : 0;\n"
        "        p.systemCurrentInMa = (pagani_bm_has(&b, PbmUsbCurrent) && v[PbmUsbCurrent] > 0)\n"
        "            ? uint32_t(v[PbmUsbCurrent] / 1000) : 0;",
        "        p.systemVoltageInMv = (pagani_bm_has(&b, PbmUsbVoltage) && v[PbmUsbVoltage] > 0)\n"
        "            ? uint32_t(v[PbmUsbVoltage] / 1000) : 0;\n"
        "        const bool hqValid = p.systemVoltageInMv > 0 && pagani_bm_has(&b, PbmLenovoIbusTotal) &&\n"
        "            v[PbmLenovoIbusTotal] >= 0 && v[PbmLenovoIbusTotal] <= 8192;\n"
        "        p.systemCurrentInMa = hqValid ? uint32_t(v[PbmLenovoIbusTotal]) :\n"
        "            ((pagani_bm_has(&b, PbmUsbCurrent) && v[PbmUsbCurrent] > 0) ? uint32_t(v[PbmUsbCurrent] / 1000) : 0);",
        "PowerSourceMap prefer HQ47",
    )


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(f"Usage: {sys.argv[0]} <erhai/drivers/soc/power>")
    apply(Path(sys.argv[1]))
    print("Applied TB378FC power overlay successfully.")
