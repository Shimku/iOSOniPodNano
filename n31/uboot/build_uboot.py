#!/usr/bin/env python3
"""Build FreeMyiPod U-Boot (s5l87xx) with N31 DFU/recovery config into build/uboot/u-boot.bin."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

UBOOT_DIR = Path(__file__).resolve().parent
N31 = UBOOT_DIR.parent
REPO = N31.parent
BUILD = REPO / 'build'
OUTPUT = BUILD / 'uboot'

UBOOT_REPO = 'https://github.com/freemyipod/u-boot.git'
UBOOT_PIN = '81b835f09c2daf4ea847334d7347340228b3248d'

BOOTCMD = (
    "setenv dfu_alt_info '"
    "firmware ram 0x09e00000 0x01a00000;"
    "logbuf ram 0x0b900000 0x40000;"
    "dram ram 0x08000000 0x04000000;"
    "bootrom ram 0x20000000 0xc800'; "
    "while true; do "
    "mw.l 0x09e00000 0; "
    "dfu 0 ram 0 90; "
    "if itest *0x09e00000 == 0; then reset; else go 0x09e00000; fi; "
    "done"
)


def _brew_prefix() -> str:
    try:
        return subprocess.check_output(['brew', '--prefix'], text=True).strip()
    except Exception:
        return '/opt/homebrew' if os.path.isdir('/opt/homebrew') else '/usr/local'


def _ensure_source() -> Path:
    local_src = BUILD / 'freemyipod-u-boot'
    sibling_src = REPO.parent / 'freemyipod-u-boot'
    if (local_src / 'Makefile').exists():
        return local_src
    if (sibling_src / 'Makefile').exists():
        return sibling_src
    BUILD.mkdir(parents=True, exist_ok=True)
    if local_src.exists():
        shutil.rmtree(local_src)
    print(f'[uboot] fetching FreeMyiPod U-Boot ({UBOOT_PIN[:12]}) into {local_src}...')
    subprocess.run(['git', 'init', '-q', str(local_src)], check=True)
    subprocess.run(['git', '-C', str(local_src), 'remote', 'add', 'origin', UBOOT_REPO], check=True)
    subprocess.run(['git', '-C', str(local_src), 'fetch', '--depth', '1', 'origin', UBOOT_PIN], check=True)
    subprocess.run(['git', '-C', str(local_src), 'checkout', '-q', '-f', UBOOT_PIN], check=True)
    return local_src


def main():
    source = _ensure_source()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    brew = _brew_prefix()
    env = dict(os.environ)
    env['PATH'] = f'{brew}/bin:' + env.get('PATH', '')
    gmake = shutil.which('gmake', path=env['PATH']) or 'gmake'
    jobs = str(os.cpu_count() or 4)
    command = [
        gmake, '-C', str(source), f'O={OUTPUT}',
        'CROSS_COMPILE=arm-none-eabi-',
        f'HOSTCFLAGS=-I{brew}/opt/openssl@3/include',
        f'HOSTLDFLAGS=-L{brew}/opt/openssl@3/lib',
    ]

    subprocess.run(command + ['apple_n31_defconfig'], env=env, check=True)

    # Apply N31 DFU/recovery Kconfig overrides out-of-tree
    cfg_script = source / 'scripts/config'
    cfg_file = OUTPUT / '.config'
    overrides = [
        ('--enable', 'HUSH_PARSER'),
        ('--enable', 'DFU_TIMEOUT'),
        ('--set-val', 'BOOTDELAY', '0'),
        ('--set-str', 'BOOTCOMMAND', BOOTCMD),
    ]
    for ov in overrides:
        subprocess.run([str(cfg_script), '--file', str(cfg_file), *ov], env=env, check=True)
    subprocess.run(command + ['olddefconfig'], env=env, check=True)
    subprocess.run(command + [f'-j{jobs}'], env=env, check=True)

    revision = subprocess.check_output(
        ['git', '-C', str(source), 'rev-parse', 'HEAD'], text=True).strip()
    artifacts = {}
    for name in ('u-boot.bin', 'u-boot', '.config', 'u-boot.dtb'):
        data = (OUTPUT / name).read_bytes()
        artifacts[name] = {'bytes': len(data),
                           'sha256': hashlib.sha256(data).hexdigest()}
    report = {'source_revision': revision, 'artifacts': artifacts,
              'bootcommand': BOOTCMD}
    (OUTPUT / 'build-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'[uboot] built {OUTPUT / "u-boot.bin"} ({artifacts["u-boot.bin"]["bytes"]} B)')


if __name__ == '__main__':
    main()
