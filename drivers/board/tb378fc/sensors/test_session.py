# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Test the patched portable core without a firmware pack or device."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from apply_sensors_overlay import sleep_probes, patch_once
from sleep_session import install

src = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    dst = Path(tmp)
    for f in src.glob("Sensors*.[ch]"):
        shutil.copy(f, dst)
    cpp = dst / "Sm8750Sensors.cpp"
    shutil.copy(src / cpp.name, cpp)
    sleep_probes(cpp)
    install(dst, patch_once)
    install(dst, patch_once)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-fsanitize=address,undefined",
                    "-I", str(dst), str(Path(__file__).resolve().with_suffix(".c")),
                    "SensorsPack.c", "SensorsArena.c", "-o", "session"], cwd=dst, check=True)
    subprocess.run(["./session"], cwd=dst, check=True)
    print("PASS sleep session RPC tests")
