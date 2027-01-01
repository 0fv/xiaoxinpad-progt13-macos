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
        "// Lenovo firmware owns cell supervision, including the safety timer.",
        "ChargeModel skip supervise",
    )

    # Do not lengthen even the unused upstream watchdog when fixing design capacity.
    # This cap preserves the old fallback, not a measured Lenovo timeout.
    patch_once(
        power_dir / "ChargeCell.h",
        "uint64_t(kCell.capacityMah / 250 * 3600) * 1000",
        "uint64_t((kCell.capacityMah / 250 < 40 ? kCell.capacityMah / 250 : 40) * 3600) * 1000",
        "bound unused OPLUS watchdog",
    )

    # Expose existing GET results only. Units for 10/11 are not assumed.
    anchor = '            adapterNumber(batteryData, "DesignCapacity", (uint32_t)p.designMah);'
    patch_once(
        power_dir / "PowerSource.cpp", anchor,
        anchor + """
            if (pagani_bm_has(&b, PbmHealth) && v[PbmHealth] >= 0)
                adapterNumber(batteryData, "LenovoHealthRaw", (uint32_t)v[PbmHealth]);
            if (pagani_bm_has(&b, PbmChargeLimit) && v[PbmChargeLimit] >= 0)
                adapterNumber(batteryData, "LenovoChargeLimitRaw", (uint32_t)v[PbmChargeLimit]);
            if (pagani_bm_has(&b, PbmChargeLimitMax) && v[PbmChargeLimitMax] >= 0)
                adapterNumber(batteryData, "LenovoChargeLimitMaxRaw", (uint32_t)v[PbmChargeLimitMax]);""",
        "Lenovo firmware protection telemetry",
    )

    # 5. ErhaiPower.cpp: skip unsupported OPLUS ERHAI_READ_PDOS fallback
    patch_once(
        power_dir / "ErhaiPower.cpp",
        "bool verify = c.stage == Sm8750ContractVerify && !c.wire && !c.in_flight && !(c.features & 16u);",
        "bool verify = false;",
        "ErhaiPower disable ERHAI_READ_PDOS",
    )

    # A stale OPLUS holding/pump flag cannot override a Lenovo firmware stop.
    patch_once(
        power_dir / "PowerSourceMap.h",
        """    p.charging = p.online && !p.full && view.enabled && !view.limitHeld && (view.holding ||
        (-int64_t(v[PbmCurrent]) > 0 && (view.supervised || view.pump || v[PbmStatus] == 1)));""",
        """    p.charging = p.online && !p.full && view.enabled && !view.limitHeld &&
        pagani_bm_has(&b, PbmStatus) && v[PbmStatus] == 1 &&
        pagani_bm_has(&b, PbmCurrent) && v[PbmCurrent] < 0;""",
        "firmware status and net current govern charging indication",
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
