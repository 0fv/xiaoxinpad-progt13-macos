# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Package the normal loader and two RAM-only tools. No device access."""
import hashlib
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile

root, board, out, maint, sensors = map(lambda s: Path(s).resolve(), sys.argv[1:])
hook = runpy.run_path(str(root / 'tools/boot-hook.py'))
menu = runpy.run_path(str(root / 'boot/menu/config.py'))
sparse = runpy.run_path(str(root / 'tools/installer/sparse.py'))
normal = out / 'stage0-normal.bin'
ram = out / 'stage0-ram.bin'
uefi = out / 'boot-esp-persistent.img'
target = out / 'boot-normal.img'
# Version properties of the TB378FC .360 reference boot image, as used by seal_boot_version.
props = {'com.android.build.boot.os_version': '15',
         'com.android.build.boot.security_patch': '2025-06-05'}


def check(ok, message):
    if not ok:
        raise ValueError(message)


def check_stage(data, stage):
    raw = stage.read_bytes()
    offset = raw.index(b'STAGE0-META-V1')
    check(offset == 0x90 and data[0x2090:0x20a0] == raw[offset:offset+16], 'stage marker')
    code = bytearray(data[8192:8192+len(raw)])
    code[offset+16:offset+272] = bytes(256)
    check(code == raw, 'stage mismatch')


with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
    tmp = Path(tmp)
    check(normal.read_bytes() != ram.read_bytes(), 'RAM and persistent Stage 0 are identical')
    check(uefi.read_bytes() != maint.read_bytes(), 'maintenance firmware not isolated')
    check_stage((out / 'tb378fc-erhai-desktop-ram.img').read_bytes(), ram)
    plain = tmp / 'plain.img'
    hook['hook_boot_image'](no_android=True, stage0_path=normal, uefi_path=uefi,
                           board_path=board, output_path=plain)
    data = plain.read_bytes()
    avb = hook['parse_avb_footer'](data)
    hook['seal_boot_image'](data[:avb['original_size']], len(data), dict(avb, props=props),
                            root / 'tools/build-support/avbtool.py', target)
    data = target.read_bytes()
    check_stage(data, normal)
    check(len(data) == 96 << 20 and hook['parse_avb_footer'](data)['props'] == props, 'boot footer')
    info = hook['inspect_hooked_boot'](data)
    check(not info['have_android'] and info['shim'] == hook['read_uefi_input'](uefi.read_bytes())['shim'],
          'unexpected persistent loader')
    print('Normal boot candidate SHA256', hashlib.sha256(data).hexdigest())

    for action, name in enumerate(('backup.ram', 'verify.ram'), 1):
        header = bytearray(1040)
        struct.pack_into('<I', header, 0, len(data))
        struct.pack_into('<16sB3xI', header, 16, b'TB378FC-MAINT-1', action, 0xffffffff)
        bundle = tmp / 'request'
        bundle.write_bytes(header + data)
        hook['hook_boot_image'](no_android=True, ram=True, stage0_path=ram, uefi_path=maint,
                               board_path=board, bundle_path=bundle, manager_path=maint.parent/'UniXNU.efi',
                               output_path=out/name)
        payload = (out/name).read_bytes()
        check_stage(payload, ram)
        check(payload.count(header + data) == 1 and len(payload) > len(data), name)
        print('Verified RAM-only maintenance request', name, action)

    config = tmp / 'unixnu.toml'
    config.write_text(menu['generate_unixnu_toml'](['macos'], board_config=board))
    fat = tmp / 'esp.fat'
    subprocess.run([sys.executable, root/'tools/esp-image', out/'BOOT.BIN', fat,
                    '--blocks', '262144', '--first-lba', '14754216'], check=True)
    subprocess.run(['mmd', '-i', fat, '::/EFI/UniXNU'], check=True)
    for src, folder in [(config, 'UniXNU'), (out/'UniXNU.efi', 'UniXNU'), (sensors, 'DARWIN')]:
        dst = f'::/EFI/{folder}/{src.name}'
        subprocess.run(['mcopy', '-i', fat, src, dst], check=True)
        check(subprocess.check_output(['mcopy', '-i', fat, dst, '-']) == src.read_bytes(), dst)
    esp = out/'esp.sparse'
    sparse['encode'](fat, esp, 14754216)
    check(sparse['logical_size'](esp) == 1 << 30 and esp.stat().st_size < 240 << 20, 'ESP size')
    print('Verified 1 GiB ESP geometry and boot files')
