# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise two complete rediscoveries against the pinned synthetic SNS hub."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from apply_sensors_overlay import sleep_probes, patch_once
from sleep_session import install

src = Path(sys.argv[1]).resolve()
repo = src.parents[3]
auto = src.parent / "Sm8750Rotate"
with tempfile.TemporaryDirectory() as tmp:
    dst = Path(tmp) / "sensors"
    shutil.copytree(src, dst)
    cpp = dst / "Sm8750Sensors.cpp"
    sleep_probes(cpp)
    install(dst, patch_once)
    before = cpp.read_bytes()
    install(dst, patch_once)
    assert cpp.read_bytes() == before
    subprocess.run([sys.executable, str(src.parent / "board-header.py"),
                    str(repo / "boards/erhai/board.toml"), str(dst / "ErhaiSensorsBoard.h")], check=True)
    test = dst / "tests/streams.c"
    text = test.read_text()
    begin = text.index("static void test_service(void)")
    end = text.index("    // the same list again:", begin)
    # Reuse the existing end-to-end fixture and original test unchanged.
    setup = text[begin:end].replace("test_service(void)", "test_sns_sleep(void)")
    test.write_text(text.replace("int main(int argc", setup + """
    for (unsigned cycle = 1; cycle <= 2; ++cycle) {
        ss_sleep(&eng, 1);
        run(100);
        CHECK(ss_idle(&eng));
        ss_close_clients(&eng);
        ss_close_clients(&eng);
        sc_service(&list, 0, 1);
        ss_from_list(&eng, &list);
        CHECK(closes[0] == cycle && closes[1] == cycle);
        CHECK(!eng.ch[0].open && !eng.ch[1].open);
        CHECK(!out.light_valid && out.edge == PS_EDGE_NONE);
        const unsigned sent = list_sent;
        sc_tick(&list);
        run(1000);
        CHECK(sent == list_sent && !hub[0].enabled && !hub[1].enabled);
        ss_sleep(&eng, 0);
        for (int i = 0; i < SS_STREAMS; ++i) {
            ss_port_opened(&eng, i);
            ss_service(&eng, i, 1, 1);
        }
        run(100);
        CHECK(!hub[0].enabled && !hub[1].enabled);
        sc_service(&list, 1, 1);
        list_serve();
        CHECK(list_sent > sent && sc_settled(&list));
        ss_from_list(&eng, &list);
        run(700);
        CHECK(hub[0].enabled && hub[1].enabled && out.light_valid && out.edge == PS_EDGE_TOP);
    }
    puts("PASS SNS close, same-generation rediscovery and sampling twice");
}

int main(int argc""").replace("    test_service();", "    test_service(); test_sns_sleep();"))
    subprocess.run(["cc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I.", "-I", str(auto), "-I", str(repo / "drivers/common/include"),
                    str(test), "SensorsStream.c", "SensorsSsc.c", "SensorsPb.c", "SensorsPolicy.c", "SensorsFixed.c",
                    "SensorsOrient.c", "SensorsGuard.c", "SensorsClient.c", str(auto / "AutoStream.c"), "-lm", "-o", "sns"],
                   cwd=dst, check=True)
    subprocess.run(["./sns"], cwd=dst, check=True)
