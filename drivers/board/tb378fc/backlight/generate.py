#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Generate TB378FC dual AW99706B 12-bit backlight calibration header from board.toml."""
from pathlib import Path
import sys
import tomllib


def generate(board_path, destination):
    board = tomllib.loads(board_path.read_text())['display']['backlight']
    rows = []
    # 12-bit AW99706B brightness codes (0..4095) mapped monotonically from 15..500 nits (16.16 fixed-point).
    min_nits = 15.0
    max_nits = 500.0
    for code in range(4096):
        if code == 0:
            nits_fp = 0
        else:
            frac = code / 4095.0
            nits = min_nits + (max_nits - min_nits) * frac
            nits_fp = int(round(nits * 65536))
        rows.append(f'{{{nits_fp}u, {code}}}')
    pins = ', '.join('{%d, %d}' % tuple(pair) for pair in board['i2c_pins'])
    sinks = sum(1 << bit for bit in board['led_sources'])
    lines = [
        '// Generated from TB378FC board.toml for dual AW99706B backlight.',
        '#include <stdint.h>',
        f'constexpr uint64_t kTlmm = {board["tlmm"]:#x}ULL;',
        f'constexpr unsigned kPins[2][2] = {{{pins}}};',
        f'constexpr uint8_t kAddress = {board["address"]:#x}, kSinks = {sinks:#x};',
        'constexpr unsigned kMinLevel = 64, kLastLevel = 4095;',
        f'constexpr unsigned kBootLevel = {board["default_level"]};',
        'struct CalPoint { uint32_t nits; uint16_t code; };',
        'constexpr CalPoint kPanel[] = {',
    ]
    lines.extend('    ' + ', '.join(rows[i:i + 6]) + ',' for i in range(0, len(rows), 6))
    destination.write_text('\n'.join([*lines, '};', '']))


if __name__ == '__main__':
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
