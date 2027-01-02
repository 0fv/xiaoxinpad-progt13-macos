# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Add read-only battery and sensor file telemetry to a temporary KC."""
from pathlib import Path
import sys
from apply_power_overlay import patch_once

def apply(soc):
    power=soc/'power/ErhaiPower.cpp'
    rpc=soc/'sensors/Sm8750Sensors/SensorsRpc.c'
    # Sample on the stream owner's thread before the deadline fallback
    # clears state. No timers or sensor requests during suspend.
    close='    if (!idle) ss_force_off(gEngine);'
    patch_once(rpc.with_name('Sm8750Sensors.cpp'), close, """    for (int i = 0; i < SS_STREAMS; ++i) {
      const SsChannel &ch = gEngine->ch[i];
      const PasStream &s = i == SS_LIGHT ? gEngine->light.stream : gEngine->accel;
      note("TBstream idle=%u ch=%d open=%u up=%u off=%u dirty=%u pending=%u req=%u ok=%u refused=%u bad=%u timeout=%u closed=%u",
           unsigned(idle), i, unsigned(ch.open), unsigned(ch.up), unsigned(s.state == PAS_OFF),
           unsigned(s.dirty), unsigned(s.outstanding), ch.requests, ch.responses,
           ch.refused_hub + ch.refused_port, ch.malformed, ch.timeouts, ch.closes);
    }
""" + close, 'stream shutdown counters')
    # Only add reads in the standby diagnostic target, after USB state.
    proto=soc/'power/protocol'
    key='    PbmProbe12, PbmProbe13,'
    patch_once(proto/'BatteryBattmgr.h',key,
        '    PbmLenovoAvgCurrent, PbmLenovoAvgPower,\n'+key,'standby fields')
    key='    [PbmProbe12] ='
    patch_once(proto/'BatteryBattmgr.c',key,
        '    [PbmLenovoAvgCurrent] = {PBM_OP_BATTERY_GET, 27, NA, F_LAYOUT},\n'
        '    [PbmLenovoAvgPower] = {PBM_OP_BATTERY_GET, 23, NA, F_LAYOUT},\n'+key,'Lenovo average GETs')
    key='struct Session {'
    patch_once(power,key,Path(__file__).with_name('standby.inc').read_text()+'\n'+key+'\n    TbStandbyMeter standby;', 'meter')
    key='            session.readAt[asked] = now;'
    patch_once(power,key,key+'''
        if (result == PbmAnswer || result == PbmCycleDone) {
            if (asked == PbmLenovoAvgCurrent || asked == PbmLenovoAvgPower) {
                const bool ok = pagani_bm_has(&b, asked);
                IOLog("TBstandby avg seq=%u ms=%llu field=%u rc=%d raw=%d now=%d uv=%d usb=%d fresh=%u\\n",
                    session.standby.seq,(unsigned long long)now,pbat_le32(f.bytes+12),
                    (int32_t)pbat_le32(f.bytes+20),ok ? b.value[asked] : 0,
                    b.value[PbmCurrent],b.value[PbmVoltage],b.value[PbmUsbOnline],
                    unsigned(session.readAt[PbmUsbOnline] && session.readAt[PbmUsbOnline]>=session.standby.wake &&
                        session.readAt[PbmCurrent]>=session.standby.wake && session.readAt[PbmVoltage]>=session.standby.wake &&
                        now-session.readAt[PbmUsbOnline]<1500 && now-session.readAt[PbmCurrent]<1500 &&
                        now-session.readAt[PbmVoltage]<1500 && pagani_bm_has(&b,PbmCurrent) &&
                        pagani_bm_has(&b,PbmVoltage) && pagani_bm_has(&b,PbmUsbOnline)));
                if (!ok) b.external |= pagani_bm_bit(asked);
            } else if (asked == PbmChargeCounter) {
                const bool good = pagani_bm_has(&b, asked) && pbat_le32(f.bytes+12)==14;
                session.standby.counter(now, good ? b.value[PbmChargeCounter] : 0,
                    b.value[PbmCapacity], b.value[PbmVoltage]);
            } else if (asked == PbmUsbOnline) {
                session.standby.usb(now, pagani_bm_has(&b, asked) ? b.value[PbmUsbOnline] : -1);
            }
        }''','only use answered properties')
    key='                session.model.wake(slept);'
    patch_once(power,key,key+'''
                session.standby.resume(uptimeMs(), slept,
                    session.battery.in_flight && session.battery.cursor==PbmChargeCounter);''','mark wake')
    key='        else if (pagani_bm_busy(&b)) pagani_bm_timeout(&b);'
    patch_once(power,key,r"""
        else if (pagani_bm_busy(&b)) {
            if (b.in_flight && (b.cursor==PbmLenovoAvgCurrent || b.cursor==PbmLenovoAvgPower)) {
                IOLog("TBstandby avg timeout field=%u\n",pagani_bm_property(&b,b.cursor));
                b.external |= pagani_bm_bit(b.cursor);
            }
            pagani_bm_timeout(&b);
        }""",'suppress timed out probes')
    key='        c->status.opens++;'
    patch_once(rpc,key,key+'''
        if (same(path,"/vendor/etc/sensors/config/sns_aont.json")) {
            begin(c,&t,"TBstandby AONT open");
            snt_kd(&t,"size",(int64_t)e.size);
            end(c);
        }''','AONT open')
    key='    f->position += n;'
    # std_read and std_gets both pass through this point.
    for suffix in ['\n    c->status.reads++;','\n    put32(k->out[0].p, 0);']:
        patch_once(rpc,key+suffix,key+'''
    if (n && f->position==e.size &&
        (int)f->entry==ssp_find(&c->pack,"/vendor/etc/sensors/config/sns_aont.json")) {
        SntText t;
        begin(c,&t,"TBstandby AONT read");
        end(c);
    }
    if (n && f->position==e.size &&
        (int)f->entry==ssp_find(&c->pack,"/vendor/etc/sensors/config/sns_ccd_v6_0_sensors.json")) {
        SntText t;
        begin(c,&t,"TBstandby CCD v6 read");
        end(c);
    }
    if (n && f->position==e.size &&
        (int)f->entry==ssp_find(&c->pack,"/vendor/etc/sensors/config/sns_amd.json")) {
        SntText t;
        begin(c,&t,"TBstandby AMD read");
        end(c);
    }'''+suffix,'sensor configuration read')
if __name__=='__main__':
    apply(Path(sys.argv[1]))
