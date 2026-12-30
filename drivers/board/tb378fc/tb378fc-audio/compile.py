#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compile TB378FC quad AW88480 audio transport + CoreAudio/DP audio output frontend."""
from pathlib import Path
import runpy
import subprocess
import sys

here = Path(__file__).resolve().parent
repo = Path('/project')
work = Path('/build/audio')
work.mkdir(exist_ok=True)
local = repo / 'drivers/soc'
audio = local / 'audio/Sm8750Audio'
adsp = local / 'power/Sm8750Power'
drivers = runpy.run_path(str(repo / 'tools/build-support/drivers.py'))

subprocess.run([sys.executable, local / 'audio/board-header.py', drivers['BOARD']['TOML'], work / 'ErhaiAudioBoard.h'], check=True)
subprocess.run([sys.executable, local / 'audio-input/board-header.py', drivers['BOARD']['TOML'], work / 'ErhaiMicBoard.h'], check=True)

# Compile Tb378fcAudio: upstream AudioReach/GPR/DMA/Capture + TB378FC quad AW88480 amp driver
upstream_audio_cpp = [p for p in sorted((local / 'audio').glob('*.cpp')) if p.name != 'Aw88261.cpp']
sources = [
    *upstream_audio_cpp,
    here / 'Aw88480.cpp',
    *sorted((local / 'audio-input').glob('*.cpp')),
    *(audio / n for n in ('Sm8750Gpr.c', 'Sm8750AudioReach.c', 'AudioSequence.c')),
]
drivers['compile_driver'](
    'Tb378fcAudio',
    sources,
    [local / 'audio', local / 'audio-input', audio, work, drivers['INCLUDE'], adsp],
    descriptor=here / 'Tb378fcAudio.json',
)

# Compile Tb378fcAudioOutput: CoreAudio speaker + microphone + DP external display audio frontend
out_local = local / 'audio-output'
stage = work / 'output-frontend'
stage.mkdir(exist_ok=True)
channels = drivers['BOARD']['CONFIG']['audio']['capture']['channels']
(stage / 'ErhaiAudioFrontend.h').write_text(
    '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
    '#pragma once\n'
    f'namespace erhai_frontend {{ constexpr unsigned inputChannels = {channels}; }}\n'
)
drivers['compile_driver'](
    'Tb378fcAudioOutput',
    [out_local / 'ErhaiAudioOutput.cpp', audio / 'Sm8750AudioDevice.cpp'],
    [stage, local / 'audio', audio, drivers['INCLUDE']],
    descriptor=here / 'Tb378fcAudioOutput.json',
)
