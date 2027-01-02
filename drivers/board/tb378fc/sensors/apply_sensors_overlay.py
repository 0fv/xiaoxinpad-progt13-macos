#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Embed TB378FC's verified stock sensor pack as a read-only fallback in Sm8750Sensors."""
import hashlib
from pathlib import Path
import sys

EXPECTED_SIZE = 437052
EXPECTED_SHA256 = "ee88d58033883c4bb8143d0fa23c45ecf9050ce570a378e68b38896138c150ed"


def patch_once(path: Path, old: str, new: str, label: str) -> None:
    text = path.read_text()
    if new in text:
        return
    count = text.count(old)
    if count != 1:
        raise RuntimeError(f"{path.name}: expected 1 occurrence for {label}, found {count}")
    path.write_text(text.replace(old, new, 1))


def patch_disable(sensors_dir: Path) -> None:
    anchor = "static void response(SsEngine *e, int i, const SscQmi *m, uint64_t at)"
    patch_once(
        sensors_dir / "SensorsStream.c",
        anchor,
        """/* ssc_qmi_tlv cannot distinguish absence from a truncated TLV.
 * Require one result and tolerate absent, but not partial, optional fields. */
static int tb_stream_reply_complete(const SscQmi *m)
{
    unsigned seen = 0;
    for (uint32_t at = 0; at < m->length;) {
        if (m->length - at < 3) return 0;
        const uint8_t *p = m->tlvs + at;
        const uint32_t n = p[1] | ((uint32_t)p[2] << 8);
        if (n > m->length - at - 3) return 0;
        unsigned bit = p[0] == 2 ? 1 : p[0] == 0x10 ? 2 : p[0] == 0x11 ? 4 : 0;
        if ((seen & bit) || (bit && n < (bit == 2 ? 8u : 4u))) return 0;
        seen |= bit;
        at += 3 + n;
    }
    return (seen & 1u) != 0;
}

""" + anchor,
        "validate sensor stream response fields",
    )
    patch_once(
        sensors_dir / "SensorsStream.c",
        "    const int bad = ssc_qmi_response(m, &r);\n    const int ok = !bad && ssc_response_ok(&r);",
        """    const int bad = !tb_stream_reply_complete(m) || ssc_qmi_response(m, &r);
    /* No QMI result: the remote may have applied the request. Keep its
     * transaction outstanding for a valid reply or the existing timeout.
     * A concurrent suspend can still close the port at its own deadline. */
    if (bad) {ch->malformed++; return;}
    const int ok = ssc_response_ok(&r);""",
        "do not treat a missing result as a rejected enable",
    )
    patch_once(
        sensors_dir / "SensorsStream.c",
        "    pas_response(s, ok, at);\n    result(e, ok);",
        """    pas_response(s, ok, at);
    /* TB378FC: a failed disable leaves remote state unknown. Keep retry
     * backoff and let the sleep deadline close this client's port. */
    if (action == PAS_ACT_DISABLE && !ok) s->dirty = 1;
    result(e, ok);""",
        "preserve unknown state on a rejected disable",
    )


def apply(sensors_dir: Path, pack_path: Path) -> None:
    blob = pack_path.read_bytes()
    digest = hashlib.sha256(blob).hexdigest()
    if len(blob) != EXPECTED_SIZE or digest != EXPECTED_SHA256:
        raise ValueError(f"Unexpected sensor pack: size={len(blob)} sha256={digest}")

    patch_disable(sensors_dir)
    # The Lenovo registry reads json.lst on vendor. Check both layouts for
    # the ESP and embedded pack diagnostics, leaving file lookup unchanged.
    patch_once(
        sensors_dir / "SensorsLoad.c",
        '    if (ssp_find(pack, "/odm/etc/sensor/config/json_list") >= 0) bits |= SL_HAS_JSON_LIST;',
        '    if (ssp_find(pack, "/vendor/etc/sensors/config/json.lst") >= 0 ||\n'
        '        ssp_find(pack, "/odm/etc/sensor/config/json_list") >= 0) bits |= SL_HAS_JSON_LIST;',
        "recognize Lenovo sensor configuration list",
    )
    lines = [
        "// SPDX-License-Identifier: LicenseRef-Lenovo-TB378FC-Stock",
        "// Generated ephemerally during CI from TB378_ZUXOS_2.0.10.360 stock sensor config.",
        "#pragma once",
        "#include <stdint.h>",
        "alignas(8) static const uint8_t kTb378fcEmbeddedPack[] = {",
    ]
    for i in range(0, len(blob), 16):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) + ",")
    lines.append("};")
    (sensors_dir / "Tb378fcEmbeddedPack.h").write_text("\n".join(lines) + "\n")

    cpp = sensors_dir / "Sm8750Sensors.cpp"
    patch_once(
        cpp,
        '#include "SensorsText.h"\n',
        '#include "SensorsText.h"\n#include "Tb378fcEmbeddedPack.h"\n',
        "include Tb378fcEmbeddedPack.h",
    )

    helper = """static int loadEmbeddedPack()
{
  SspHeader h;
  SspPack table;
  if (ssp_header(kTb378fcEmbeddedPack, uint32_t(sizeof kTb378fcEmbeddedPack), &h) ||
      ssp_open(&table, &h, kTb378fcEmbeddedPack + SSP_HEADER))
    return SL_INVALID;
  gPack = static_cast<uint8_t *>(IOMallocData(sizeof kTb378fcEmbeddedPack));
  if (!gPack) return SL_READ;
  memcpy(gPack, kTb378fcEmbeddedPack, sizeof kTb378fcEmbeddedPack);
  if (ssp_header(gPack, uint32_t(sizeof kTb378fcEmbeddedPack), &h) ||
      ssp_open(&table, &h, gPack + SSP_HEADER)) {
    IOFreeData(gPack, sizeof kTb378fcEmbeddedPack);
    gPack = nullptr;
    return SL_INVALID;
  }
  gPackBytes = uint32_t(sizeof kTb378fcEmbeddedPack);
  gPackBits = sl_contents(&table);
  snprintf(gPackText, sizeof gPackText, "ok: %u entries, %u bytes;%s%s%s%s; embedded", table.count, gPackBytes,
           gPackBits & SL_HAS_REG_CONFIG ? " sns_reg_config" : " NO sns_reg_config",
           gPackBits & SL_HAS_JSON_LIST ? " json.lst" : " NO json.lst",
           gPackBits & SL_HAS_REGISTRY ? " registry" : " NO registry (stock defaults)",
           gPackBits & SL_HAS_SOC0 ? " soc0" : " NO soc0");
  return SL_OK;
}

void loadPack()"""
    patch_once(cpp, "void loadPack()", helper, "add loadEmbeddedPack helper")

    patch_once(
        cpp,
        '  if (!native_ufs_part_find(SL_PARTITION, &lun, &first, &blocks)) {\n'
        '    strlcpy(gPackText, "no ESP partition (\\"" SL_PARTITION "\\" not in the UFS partition tables, or the UFS host is down)", sizeof gPackText);\n'
        '    note("pack: %s", gPackText);\n'
        '    __atomic_store_n(&gPackState, SL_NOT_FOUND, __ATOMIC_RELEASE);\n'
        '    wake(&gRpcEvents, kEvPack);\n'
        '    return;\n'
        '  }',
        '  if (!native_ufs_part_find(SL_PARTITION, &lun, &first, &blocks)) {\n'
        '    const int erc = loadEmbeddedPack();\n'
        '    if (erc != SL_OK) strlcpy(gPackText, "no ESP partition (\\"" SL_PARTITION "\\" not in the UFS partition tables, or the UFS host is down)", sizeof gPackText);\n'
        '    note("pack: %s", gPackText);\n'
        '    __atomic_store_n(&gPackState, erc == SL_OK ? SL_OK : SL_NOT_FOUND, __ATOMIC_RELEASE);\n'
        '    wake(&gRpcEvents, kEvPack);\n'
        '    return;\n'
        '  }',
        "fallback when ESP partition missing",
    )

    patch_once(
        cpp,
        '  if (volume) IOFreeType(volume, FatVolume);\n'
        '  if (rc != SL_OK) snprintf(gPackText, sizeof gPackText, "%s (%s on the ESP)", sl_error_name(rc), SL_PATH);',
        '  if (volume) IOFreeType(volume, FatVolume);\n'
        '  if (rc != SL_OK) rc = loadEmbeddedPack();\n'
        '  if (rc != SL_OK) snprintf(gPackText, sizeof gPackText, "%s (%s on the ESP)", sl_error_name(rc), SL_PATH);',
        "fallback when ESP pack load fails",
    )


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(f"Usage: {sys.argv[0]} <erhai/drivers/soc/sensors/Sm8750Sensors> <erhai-sensors.pack>")
    apply(Path(sys.argv[1]), Path(sys.argv[2]))
    print("Applied TB378FC embedded sensors pack overlay successfully.")
