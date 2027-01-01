# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run against the pinned upstream sources or an already overlaid checkout."""
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

tests = Path(__file__).resolve().parent
sys.path.insert(0, str(tests.parent))
from apply_sleepstate import install

with tempfile.TemporaryDirectory() as tmp:
    tree = Path(tmp)
    soc = Path(sys.argv[1]) / 'drivers/soc'
    for sub in ('power/Sm8750Power','adsp'):
        shutil.copytree(soc/sub, tree/sub)
    install(tree)
    install(tree)
    power = tree/'power/Sm8750Power'
    core = (power/'Sm8750Adsp.cpp').read_text()
    owner = (tree/'adsp/ErhaiAdsp.cpp').read_text()
    for src, ordered in [(core, ['gStopEntry = qcom_smp2p_add_entry', 'tb378sleep::prepare()',
                                'if (!enableDoorbells())', 'stage(Sm8750AdspReady);', 'tb378sleep::publish(']),
                         (owner, ['tb378_sleep_config(wakeAction', 'sm8750_adsp_start();',
                                  'tb378_sleep_transition(false);','tb378_sleep_transition(true);',
                                  'sm8750_adsp_wake_drain();'])]:
        assert all(src.count(k)==1 for k in ordered)
        positions = [src.index(k) for k in ordered]
        assert positions == sorted(positions)
    flags = ['-Wall','-Wextra','-Werror','-I',str(power)]
    sp.run(['clang','-std=c11',*flags,'-c',power/'QcomSmp2p.c','-o',tree/'p.o'],check=True)
    sp.run(['clang++','-std=c++17',*flags,tests/'sleepstate.cpp',tree/'p.o','-o',tree/'test'],check=True)
    sp.run([tree/'test'],check=True)
