// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host unit tests for TB378FC ErhaiPower overlay (QTI/Lenovo autonomous charging + HQ47 telemetry).
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "BatteryWire.h"
#include "PowerSourceMap.h"

static void buildReply(uint8_t out[PBM_REQUEST_BYTES], uint32_t op, uint32_t prop, int32_t val, int32_t rc)
{
    pbat_put32(out, PBM_OWNER);
    pbat_put32(out + 4, PBM_TYPE_REQUEST);
    pbat_put32(out + 8, op);
    pbat_put32(out + 12, prop);
    pbat_put32(out + 16, uint32_t(val));
    pbat_put32(out + 20, uint32_t(rc));
}

static void testWriteRefusal()
{
    PbmState b;
    erhai_battery_init(&b);
    b.layout = PbmLayoutOplus;
    b.layout_assumed = 0;

    // Every AP-side write must be refused (-2), including Lenovo charge threshold props 25/26.
    assert(pagani_bm_set(&b, PBM_OP_BATTERY_SET, 25, 9000, 1) == -2);
    assert(pagani_bm_set(&b, PBM_OP_BATTERY_SET, 26, 9000, 2) == -2);
    assert(pagani_bm_set(&b, PBM_OP_BATTERY_SET, PbmPropFloatVoltage, 4450, 3) == -2);
    assert(pagani_bm_set(&b, PBM_OP_BATTERY_SET, PbmPropChargeControlLimit, 2000000, 4) == -2);
    assert(pagani_bm_set(&b, PBM_OP_USB_SET, PbmPropUsbInputLimit, 1500000, 5) == -2);
    assert(b.queued == 0 && !b.set_in_flight);
    printf("PASS: pagani_bm_set refuses all writes\n");
}

static void testRefreshAndHq47()
{
    PbmState b;
    erhai_battery_init(&b);
    pagani_bm_refresh(&b, 1);

    bool sawHq47 = false;
    uint8_t req[PBM_REQUEST_BYTES], resp[PBM_REQUEST_BYTES];
    for (int step = 0; step < 64; ++step) {
        const uint32_t n = pagani_bm_next(&b, req);
        if (!n) break;
        assert(n == PBM_REQUEST_BYTES);
        const uint32_t op = pbat_le32(req + 8);
        const uint32_t prop = pbat_le32(req + 16);

        // Must never query the 7 suppressed OPLUS-only fields.
        if (op == PBM_OP_BATTERY_GET) {
            assert(prop != 24 && prop != 30 && prop != 40);
        } else if (op == PBM_OP_USB_GET) {
            assert(prop != 21 && prop != 26 && prop != 33 && prop != 36);
        } else if (op == PBM_OP_LENOVO_HQ_GET) {
            assert(prop == 47);
            sawHq47 = true;
        } else {
            assert(false && "unexpected opcode");
        }

        int32_t val = 0;
        if (op == PBM_OP_LENOVO_HQ_GET && prop == 47) val = 5888;
#ifdef TB_TEST_AVERAGES
        if (op == PBM_OP_BATTERY_GET && prop == 27) val = -456700;
        if (op == PBM_OP_BATTERY_GET && prop == 23) val = 1740000;
#endif
        buildReply(resp, op, prop, val, 0);
        const int r = erhai_battery_receive(&b, resp, PBM_REQUEST_BYTES);
        assert(r == PbmAnswer || r == PbmCycleDone);
    }

#ifdef TB_TEST_AVERAGES
    assert(pagani_bm_has(&b, PbmLenovoAvgCurrent) && b.value[PbmLenovoAvgCurrent] == -456700);
    assert(pagani_bm_has(&b, PbmLenovoAvgPower) && b.value[PbmLenovoAvgPower] == 1740000);
    puts("PASS: Lenovo average GETs 27 and 23 preserve signed responses");
#endif
    assert(sawHq47);
    assert(pagani_bm_has(&b, PbmLenovoIbusTotal));
    assert(b.value[PbmLenovoIbusTotal] == 5888);
    assert(!pagani_bm_has(&b, PbmChargeEnable));
    assert(!pagani_bm_has(&b, PbmAuth));
    assert(!pagani_bm_has(&b, PbmHmac));
    assert(!pagani_bm_has(&b, PbmUsbCid));
    assert(!pagani_bm_has(&b, PbmUsbFastType));
    assert(!pagani_bm_has(&b, PbmUsbPpsStatus));
    assert(!pagani_bm_has(&b, PbmUsbPpsMax));
    printf("PASS: refresh skips OPLUS-only fields and reads HQ47\n");
}

static void testPowerMapHq47()
{
    PbmState b;
    erhai_battery_init(&b);
    Sm8750ChargeContract c = {};
    erhaipower::ChargeView view = {};
    view.enabled = true;

    b.value[PbmCapacity] = 3700;
    b.value[PbmFull] = 11409000;
    b.value[PbmDesign] = 12000000;
    b.value[PbmChargeCounter] = 4221330;
    b.value[PbmVoltage] = 4139000;
    b.value[PbmCurrent] = -10848000;
    b.value[PbmStatus] = 1;
    b.value[PbmUsbOnline] = 1;
    b.value[PbmUsbVoltage] = 9409000;
    b.value[PbmUsbCurrent] = 9000;
    b.value[PbmUsbType] = 8;
    b.value[PbmUsbAdapter] = 8;
    b.value[PbmUsbRealType] = 8;
    b.value[PbmLenovoIbusTotal] = 5888;
    b.valid = pagani_bm_bit(PbmUsbOnline) | pagani_bm_bit(PbmUsbVoltage) |
              pagani_bm_bit(PbmUsbCurrent) | pagani_bm_bit(PbmUsbType) |
              pagani_bm_bit(PbmUsbAdapter) | pagani_bm_bit(PbmUsbRealType) |
              pagani_bm_bit(PbmLenovoIbusTotal);

    auto p = erhaipower::mapPower(b, c, view, 1000);
    assert(p.valid && p.online);
    assert(p.systemVoltageInMv == 9409);
    assert(p.systemCurrentInMa == 5888);
    assert(p.systemPowerInMw == 55400);

    // Fallback when HQ47 is missing, negative, or above sanity cap (8192 mA).
    b.valid &= ~pagani_bm_bit(PbmLenovoIbusTotal);
    p = erhaipower::mapPower(b, c, view, 1000);
    assert(p.systemCurrentInMa == 9);

    b.valid |= pagani_bm_bit(PbmLenovoIbusTotal);
    b.value[PbmLenovoIbusTotal] = -1;
    p = erhaipower::mapPower(b, c, view, 1000);
    assert(p.systemCurrentInMa == 9);

    b.value[PbmLenovoIbusTotal] = 8193;
    p = erhaipower::mapPower(b, c, view, 1000);
    assert(p.systemCurrentInMa == 9);

    // Zero VBUS must not use HQ47.
    b.value[PbmLenovoIbusTotal] = 5888;
    b.value[PbmUsbVoltage] = 0;
    p = erhaipower::mapPower(b, c, view, 1000);
    assert(p.systemVoltageInMv == 0 && p.systemCurrentInMa == 9);

    printf("PASS: mapPower prefers HQ47 and falls back cleanly\n");
}

int main()
{
    testWriteRefusal();
    testRefreshAndHq47();
    testPowerMapHq47();
    printf("ALL TB378FC POWER HOST TESTS PASSED\n");
    return 0;
}
