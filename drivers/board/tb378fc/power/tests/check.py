"""Build against a disposable copy of the pinned power driver."""
from pathlib import Path
import subprocess as sp
import re
import tomllib
import shutil
import sys
import tempfile

tests = Path(__file__).resolve().parent
board = tests.parents[4] / 'boards/tb378fc/board.toml'
limits = tomllib.loads(board.read_text())['power']['lenovo']['thermal_mitigation_ua']
if len(limits) != 15 or sorted(limits, reverse=True) != limits or min(limits) <= 0:
    raise ValueError('invalid thermal reference')
if len(sys.argv) == 3:
    dt = Path(sys.argv[2]).read_text()
    matches = re.findall(r'target\s*=\s*<&battery_charger>;\s*__overlay__\s*\{[^}]*?qcom,thermal-mitigation\s*=\s*<([^>]+)>', dt)
    if len(matches) != 1 or limits != [int(v, 0) for v in matches[0].split()]:
        raise ValueError('stock thermal mitigation mismatch')
    print('PASS: all 15 entries match stock battery_charger', flush=True)

with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp)
    power = shutil.copytree(Path(sys.argv[1]) / 'drivers/soc/power', out / 'power')
    sp.run([sys.executable, tests.parent / 'apply_power_overlay.py', power], check=True)
    model = (power / 'ChargeModel.h').read_text()
    if len(re.findall(r'\bsupervise\s*\(', model)) != 1:
        raise ValueError('unexpected OPLUS supervision call or definition')
    sp.run([sys.executable, power / 'compile.py', '--header', board, out / 'ErhaiPowerBoard.h'], check=True)
    flags = ['-Wall', '-Wextra', '-Werror', '-I.', '-Iprotocol', '-ISm8750Power', '-Itests/power-source', '-I..']
    sp.run(['clang', '-std=c11', *flags, '-c', 'protocol/BatteryBattmgr.c', '-o', '../bm.o'], cwd=power, check=True)
    if 'PbmLenovoAvgCurrent' in (power/'protocol/BatteryBattmgr.h').read_text():
        flags.append('-DTB_TEST_AVERAGES')
    for name in ('tb378fc_power_host.cpp', 'protection.cpp'):
        sp.run(['clang++', '-std=c++17', *flags, tests / name, '../bm.o', '-o', '../test'], cwd=power, check=True)
        sp.run([out / 'test'], check=True)
