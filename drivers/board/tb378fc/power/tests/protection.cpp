// SPDX-License-Identifier: BSD-2-Clause-Patent
#define main upstream_power_test
#include "tests/power-source/power_source.cpp"
#undef main
#include "ChargeCell.h"

static const OSNumber *raw(const char *name) {
    auto data = dynamic_cast<const OSDictionary *>(published->psProperty("BatteryData"));
    assert(data);
    return dynamic_cast<const OSNumber *>(data->getObject(name));
}

int main() {
    static_assert(kCell.capacityMah == 12000 && kCell.series == 1);
    static_assert(Cell::maxChargeMs <= 40ULL * 3600000);
    IOService owner;
    ChargeView view = {};
    view.enabled = true;
    Sm8750ChargeContract contract = {};
    auto b = makeBattery(4139000, -1000000, true);
    b.value[PbmDesign] = 12000000;
    b.value[PbmFull] = 11409000;
    b.value[PbmHealth] = 1;
    b.value[PbmChargeLimit] = 0;
    b.value[PbmChargeLimitMax] = 15;
    b.valid |= pagani_bm_bit(PbmHealth) | pagani_bm_bit(PbmChargeLimit) | pagani_bm_bit(PbmChargeLimitMax);
    assert(publish(&owner, b, contract, view, 10000));
    assert(raw("DesignCapacity")->value() == 12000 && raw("FullChargeCapacity")->value() == 11409);
    assert(raw("LenovoHealthRaw")->value() == 1 && raw("LenovoChargeLimitRaw")->value() == 0);
    assert(raw("LenovoChargeLimitMaxRaw")->value() == 15);
    assert(published->isCharging());
    view.holding = view.pump = true;
    b.valid &= ~pagani_bm_bit(PbmStatus);
    assert(!mapPower(b, contract, view, 11000).charging);
    b.valid |= pagani_bm_bit(PbmStatus);
    b.valid &= ~pagani_bm_bit(PbmHealth);
    b.value[PbmChargeLimit] = -1;
    b.value[PbmChargeLimitMax] = -1;
    b.value[PbmStatus] = 3;
    assert(publish(&owner, b, contract, view, 13000));
    assert(!published->isCharging());
    assert(!raw("LenovoHealthRaw") && !raw("LenovoChargeLimitRaw") && !raw("LenovoChargeLimitMaxRaw"));
    puts("PASS: capacity, firmware charge stop, valid zero and stale protection values");
    return 0;
}
