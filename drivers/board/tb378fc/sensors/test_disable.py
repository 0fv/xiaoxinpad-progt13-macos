# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run with the Erhai source root as the only argument. No device required."""
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from apply_sensors_overlay import patch_disable

BOARD = Path(__file__).resolve().parents[4]
HARNESS = r"""
#define main upstream_main
#include "tests/streams.c"
#undef main
int main(void) {
    test_sleep();

    // Model a request that was applied, but its reply carries no result.
    // Sleep must not accept a software OFF state while the hub is still on.
    for (int i=0; i<SS_STREAMS; ++i) {
        for (int late=0; late<=1; ++late) {
            SsConfig cfg;
            ss_defaults(&cfg);
            fresh(&cfg);
            bring_up(0);
            conditions(1,1,1,1,0);
            ss_tick(&eng);
            CHECK(hub[i].pending);
            hub[i].pending = 0;
            hub[i].enabled = 1;
            uint16_t txn = hub[i].txn;
            uint8_t missing[] = {SSC_QMI_RESPONSE, (uint8_t)txn, (uint8_t)(txn>>8), 0x20, 0, 0, 0};
            deliver(i,missing,sizeof missing);
            ss_sleep(&eng,1);
            run(100);
            CHECK(hub[i].enabled && !ss_idle(&eng));
            if (late) respond(i,txn,1);
            run(700);
            if (!ss_idle(&eng)) ss_force_off(&eng);
            CHECK(ss_idle(&eng) && !closes[1-i]);
            CHECK(late ? (!hub[i].enabled && !closes[i]) : closes[i]==1);
        }
    }
    puts("PASS missing enable result with a late reply or no reply");

    // A successful transport result followed by a truncated sensor status
    // does not prove that the hub accepted the disable.
    for (int i=0; i<SS_STREAMS; ++i) {
        SsConfig cfg;
        ss_defaults(&cfg);
        fresh(&cfg);
        bring_up(0);
        conditions(1,1,1,1,0);
        run(300);
        ss_sleep(&eng,1);
        ss_tick(&eng);
        CHECK(hub[i].pending && hub[i].msg == SSC_MSG_DISABLE_REQ);
        hub[i].pending = 0;
        uint16_t txn = hub[i].txn;
        uint8_t short_status[] = {SSC_QMI_RESPONSE, (uint8_t)txn, (uint8_t)(txn>>8),
            0x20, 0, 11, 0, 2, 4, 0, 0, 0, 0, 0, 0x11, 1, 0, 1};
        deliver(i,short_status,sizeof short_status);
        run(100);
        CHECK(hub[i].enabled && !ss_idle(&eng));
        respond(i,txn,1);
        hub[i].enabled = 0;
        run(700);
        CHECK(ss_idle(&eng) && !closes[i] && !closes[1-i]);
    }
    puts("PASS truncated disable status followed by valid reply");

    for (int mask=0; mask<4; ++mask) {
        SsConfig cfg;
        ss_defaults(&cfg);
        fresh(&cfg);
        bring_up(0);
        conditions(1,1,1,1,0);
        hold_pose(9.81f,0,0,600);
        if (!hub[0].enabled || !hub[1].enabled) return 2;
        hub[0].refuse = mask & 1;
        hub[1].refuse = (mask >> 1) & 1;
        ss_sleep(&eng,1);
        run(100);
        int idle = ss_idle(&eng);
        CHECK(idle == (mask == 0));
        run(700);
        if (!ss_idle(&eng)) ss_force_off(&eng);
        run(2300);
        printf("reject(light,accel)=%d,%d idle100=%d closed=%d,%d enabled3100=%d,%d disables=%u,%u\n",
            hub[0].refuse,hub[1].refuse,idle,closes[0],closes[1],
            hub[0].enabled,hub[1].enabled,hub[0].disables,hub[1].disables);
        CHECK(ss_idle(&eng));
        for (int i=0;i<2;i++) {
            const int rejected = (mask >> i) & 1;
            CHECK(closes[i] == rejected && eng.ch[i].open == !rejected);
            CHECK(hub[i].disables == 1 && hub[i].enabled == rejected);
            hub[i].refuse = 0;
            // As in test_sleep, model a hub dropping a disconnected client.
            if (rejected) hub[i].enabled = 0;
        }
        ss_sleep(&eng,0);
        for (int i=0;i<2;i++) if (!eng.ch[i].open) {
            ss_port_opened(&eng,i);
            ss_service(&eng,i,1,1);
        }
        run(700);
        CHECK(hub[0].enabled && hub[1].enabled && clean() == 0);
    }
    // A cancelled sleep can resume before the forced-close deadline.
    SsConfig cfg;
    ss_defaults(&cfg);
    fresh(&cfg);
    bring_up(0);
    conditions(1,1,1,1,0);
    hold_pose(9.81f,0,0,600);
    hub[SS_ACCEL].refuse = 1;
    ss_sleep(&eng,1);
    run(100);
    CHECK(!ss_idle(&eng));
    hub[SS_ACCEL].refuse = 0;
    ss_sleep(&eng,0);
    run(1500);
    CHECK(hub[SS_ACCEL].disables == 2 && hub[SS_ACCEL].enabled);
    CHECK(hub[SS_ACCEL].nested == 0 && closes[SS_ACCEL] == 0);
    puts("PASS rejected disable, selective close, wake and cancelled sleep");
    return 0;
}
"""

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: test_disable.py <erhai-source-root>")
    D = Path(sys.argv[1]).resolve()/"drivers"
    T = D / "soc/sensors/Sm8750Sensors"
    AUTO = T.parent / "Sm8750Rotate"
    with TemporaryDirectory() as tmp:
        src = Path(tmp)/"audit.c"
        # TB378FC's light service sends a single lux value, not the upstream RGB array.
        mock = (T/"tests/streams.c").read_text()
        old = "ev = sensor_event(v, 16, 3, h->packed);"
        assert mock.count(old) == 1
        mock = mock.replace(old, "ev = sensor_event(&v[SS_RGB_LUX], 1, 3, h->packed);")
        src.write_text(HARNESS.replace('#include "tests/streams.c"', mock))
        exe = Path(tmp)/"audit"
        auto = AUTO/"AutoStream.c"
        out = Path(tmp)
        subprocess.run([sys.executable,T.parent/"board-header.py",BOARD/"boards/tb378fc/board.toml",
                        out/"ErhaiSensorsBoard.h"],check=True)
        shutil.copy(T/"SensorsStream.c", out)
        patch_disable(out)
        patch_disable(out)
        sources = [out/"SensorsStream.c"] + [T/f"Sensors{x}.c" for x in "Ssc Pb Policy Fixed Orient Guard Client".split()]
        subprocess.run(["cc","-std=c11","-O1","-fsanitize=address,undefined","-fno-sanitize-recover=all",
                        "-I",T/"tests","-I",T,"-I",D/"common/include","-I",AUTO,"-I",out,
                        src,*sources,auto,"-lm","-o",exe],check=True)
        raise SystemExit(subprocess.run([exe]).returncode)
