# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Add read-only battery and sensor file telemetry to a temporary KC."""
from pathlib import Path
import sys
from apply_power_overlay import patch_once

def apply(soc):
    power=soc/'power/ErhaiPower.cpp'
    rpc=soc/'sensors/Sm8750Sensors/SensorsRpc.c'
    key='struct Session {'
    patch_once(power,key,Path(__file__).with_name('standby.inc').read_text()+'\n'+key+'\n    TbStandbyMeter standby;', 'meter')
    key='            session.readAt[asked] = now;'
    patch_once(power,key,key+'''
        if (result == PbmAnswer || result == PbmCycleDone) {
            if (asked == PbmChargeCounter) {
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
    }'''+suffix,'AONT read')
if __name__=='__main__':
    apply(Path(sys.argv[1]))
