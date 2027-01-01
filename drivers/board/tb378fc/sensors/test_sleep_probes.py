#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run against a clean pinned Sm8750Sensors directory, without any stock pack."""
from pathlib import Path
import subprocess
import sys
import tempfile
from apply_sensors_overlay import sleep_probes


def check(src):
    core = (src / "SensorsRpc.c").read_text()
    assert "c->pack_done = 1;\n        c->status.stage = SsrStPack;\n        c->phase = PhaseAttach;\n        return 1;" in core
    assert "case PhaseAttach: return attach(c);" in core
    with tempfile.TemporaryDirectory() as tmp:
        cpp = Path(tmp) / "test.cpp"
        cpp.write_bytes((src / "Sm8750Sensors.cpp").read_bytes())
        sleep_probes(cpp)
        text = cpp.read_text()
        sleep_probes(cpp)
        assert cpp.read_text() == text
        select = text[text.index("  tbProbe ="):text.index("  gArgs.delay =")]
        gate = text[text.index("    if (tbProbe &&"):text.index("    const uint32_t attaches =")]
        assert text.index(gate) < text.index("if (!ssr_core_step(gCore))")
        cpp.write_text("""
#include <cassert>
#include <cstdint>
struct { unsigned level; } gArgs;
unsigned tbProbe, maps, steps;
enum { SsrStPack = 2 };
struct Core { bool pack_done, attached; struct { unsigned attaches, calls, stage; } status; };
int opPrepare(void *) { ++maps; return 0; }
void note(const char *, ...) {}
void step(Core *gCore) {
""" + gate + """
  ++steps;
}
int main() {
  for (unsigned level = 0; level <= 7; ++level) {
    gArgs.level = level;
""" + select + """
    bool probe = level == 5 || level == 6;
    assert(gArgs.level == (probe ? 2 : level > 4 ? 4 : level));
    assert(tbProbe == (probe ? level : 0));
    maps = steps = 0;
    Core c = {false, false, {0, 0, SsrStPack}};
    step(&c);
    assert(steps == 1 && !maps);
    c.pack_done = true;
    step(&c);
    assert(steps == (probe ? 1u : 2u) && maps == (level == 6));
    c.attached = true;
    step(&c);
    assert(steps == (probe ? 2u : 3u));
  }
}
""")
        exe = Path(tmp) / "test"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    check(Path(sys.argv[1]))
    print("PASS sensor probe modes and pre-attach boundary")
