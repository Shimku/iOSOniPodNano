#!/usr/bin/env python3
"""Host-controlled RetailOS -> U-Boot chainloader (DRY=1 verification and DRY=0 handoff)."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib

import plistlib

N31 = Path(__file__).resolve().parent.parent
REPO = N31.parent
CHAINLOAD = N31 / 'chainloader'
BUILD = REPO / 'build'
NANO_SCSI = BUILD / 'nano_scsi'
BOOTSTRAP_BIN = BUILD / 'bootstrap.bin'

REPORT = 0x086c9b84
SCRATCH = 0x180
HANDLER_SHA256 = '59300a5daa7d011b35482d39a0ca8da310e652947a7c56569c64f906ef42df3e'

BOOT_ADDR = REPORT + SCRATCH        # 0x086c9d04 (56 bytes -> 0x086c9d3c)
CTRL_ADDR = REPORT + 0x1e0          # 0x086c9d64 (32 bytes -> 0x086c9d84)
CTRL_MAGIC = 0x42535431             # "BST1"

FN_HEAP_FREE    = 0x08417825
FN_HEAP_LARGEST = 0x0800cbb9
FN_HEAP_ALLOC   = 0x0842b441
FN_HEAP_DELETE  = 0x0842d86d
CL_SEL7_SLOT    = 0x08917714 + 7 * 4
CL_UB_DST       = 0x08000000


def _diskutil_plist(*args):
    return plistlib.loads(subprocess.check_output(['diskutil', args[0], '-plist', *args[1:]]))


def _find_ipod_disk():
    env_disk = os.environ.get('IPOD_DEV')
    if env_disk:
        return env_disk
    matches = []
    for disk in _diskutil_plist('list', 'external', 'physical').get('AllDisksAndPartitions', []):
        info = _diskutil_plist('info', disk['DeviceIdentifier'])
        if 'ipod' not in str(info.get('MediaName', '')).lower():
            continue
        matches.append('/dev/' + disk['DeviceIdentifier'])
    if len(matches) != 1:
        raise RuntimeError(f'expected one iPod disk, found {matches}; set IPOD_DEV explicitly')
    return matches[0]


def _ensure_host_bins():
    BUILD.mkdir(parents=True, exist_ok=True)
    nano_scsi_src = N31 / 'tools/nano_scsi.c'
    if not NANO_SCSI.exists() or NANO_SCSI.stat().st_mtime < nano_scsi_src.stat().st_mtime:
        subprocess.run([
            'cc', '-O2', '-framework', 'IOKit', '-framework', 'CoreFoundation',
            str(nano_scsi_src), '-o', str(NANO_SCSI),
        ], check=True)
    if not BOOTSTRAP_BIN.exists():
        elf = BUILD / 'bootstrap.elf'
        subprocess.run([
            'arm-none-eabi-gcc', '-mcpu=cortex-a5', '-mthumb', '-nostdlib',
            '-Wl,--build-id=none,-Ttext=0x086c9d04',
            str(CHAINLOAD / 'bootstrap.S'), '-o', str(elf),
        ], check=True)
        subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', str(elf), str(BOOTSTRAP_BIN)], check=True)


class FastNano:
    def __init__(self):
        _ensure_host_bins()
        self.disk = _find_ipod_disk()
        subprocess.run(['diskutil', 'unmountDisk', self.disk],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)

    def read(self, addr, length):
        with tempfile.TemporaryDirectory(prefix='nano-rd-') as td:
            out = Path(td) / 'rd.bin'
            subprocess.run([str(NANO_SCSI), self.disk, 'read',
                            hex(addr), str(length), str(out)], check=True)
            return out.read_bytes()

    def read_lba(self, lba, nblks, blk_sz=4096):
        with tempfile.TemporaryDirectory(prefix='nano-lba-') as td:
            out = Path(td) / 'lba.bin'
            subprocess.run([str(NANO_SCSI), self.disk, 'readlba',
                            str(lba), str(nblks), str(out), str(blk_sz)], check=True)
            return out.read_bytes()

    def write(self, addr, data):
        with tempfile.TemporaryDirectory(prefix='nano-wr-') as td:
            inp = Path(td) / 'wr.bin'
            inp.write_bytes(data)
            subprocess.run([str(NANO_SCSI), self.disk, 'write',
                            hex(addr), str(inp)], check=True)

    def exec(self, addr, timeout_ms=10000, ignore_err=False):
        r = subprocess.run([str(NANO_SCSI), self.disk, 'exec',
                            hex(addr), str(timeout_ms)], check=not ignore_err)
        return r.returncode

    def ensure_bootstrap(self):
        if hashlib.sha256(self.read(0x0819c1d4, 140)).hexdigest() != HANDLER_SHA256:
            raise RuntimeError('firmware C6/98 handler mismatch')
        rep = self.read(REPORT, 512)
        if struct.unpack_from('<I', rep, 0x2c)[0] != 0x32505452:
            raise RuntimeError('NanoApps boot reporter missing')
        code = BOOTSTRAP_BIN.read_bytes()
        assert len(code) <= 0x60
        cur_code = rep[SCRATCH:SCRATCH + len(code)]
        if cur_code == code:
            return
        if any(cur_code):
            raise RuntimeError('REPORT scratch already contains different code; reboot first')
        self.write(BOOT_ADDR, code)
        if self.read(BOOT_ADDR, len(code)) != code:
            raise RuntimeError('bootstrap readback mismatch')

    def call(self, fn, a0=0, a1=0, flush_addr=0, flush_len=0, noreturn=False):
        ctrl = struct.pack('<8I', fn, a0, a1, flush_addr, flush_len, 0, 0, 0)
        self.write(CTRL_ADDR, ctrl)
        if self.read(CTRL_ADDR, 32) != ctrl:
            raise RuntimeError('control block readback mismatch')
        if noreturn:
            self.exec(BOOT_ADDR | 1, timeout_ms=2000, ignore_err=True)
            return None
        self.exec(BOOT_ADDR | 1, timeout_ms=10000)
        deadline = time.monotonic() + 5.0
        while True:
            vals = struct.unpack('<8I', self.read(CTRL_ADDR, 32))
            if vals[5] == CTRL_MAGIC:
                return vals[6], vals[7]
            if time.monotonic() >= deadline:
                raise RuntimeError(f'bootstrap call timed out: ctrl={vals}')
            time.sleep(0.1)


def build_runner(base_addr, dry):
    tag = 'dry' if dry else 'real'
    elf = BUILD / f'runner_{tag}.elf'
    binf = BUILD / f'runner_{tag}.bin'
    cmd = [
        'arm-none-eabi-gcc',
        '-mcpu=cortex-a5', '-mthumb', '-O2', '-ffreestanding', '-nostdlib',
        '-fno-builtin', '-Wall', '-Wextra',
        f'-I{CHAINLOAD}',
        f'-Wl,--build-id=none,-T,{CHAINLOAD}/runner.ld,-Ttext=0x{base_addr:08x}',
    ]
    if dry:
        cmd.append('-DRUNNER_DRY=1')
    cmd += [
        str(CHAINLOAD / 'runner.c'),
        str(CHAINLOAD / 'chainload.c'),
        '-o', str(elf),
    ]
    subprocess.run(cmd, check=True)
    subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', str(elf), str(binf)], check=True)
    data = binf.read_bytes()
    if len(data) > 0xc000:
        raise RuntimeError(f'runner too large: {len(data)} bytes')
    return data


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--payload', type=Path, default=BUILD / 'uboot/u-boot.bin')
    p.add_argument('--dst', type=lambda x: int(x, 0), default=CL_UB_DST)
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--dry', action='store_true', help='DRY=1 full escalation + flush + verify + return')
    mode.add_argument('--boot', action='store_true', help='DRY=0 real takeover into payload')
    args = p.parse_args()

    payload = args.payload.read_bytes()
    pay_crc = zlib.crc32(payload) & 0xffffffff
    print(f'Payload: {args.payload} ({len(payload)} bytes, CRC32=0x{pay_crc:08x}, dst=0x{args.dst:08x})')

    nano = FastNano()
    nano.ensure_bootstrap()
    jt7 = struct.unpack('<I', nano.read(CL_SEL7_SLOT, 4))[0]
    print(f'Live jt[7] = 0x{jt7:08x}')

    heap_free, cpsr = nano.call(FN_HEAP_FREE)
    heap_largest, _ = nano.call(FN_HEAP_LARGEST)
    print(f'RetailOS CPSR=0x{cpsr:08x}, heap_free={heap_free/1024:.1f} KiB, heap_largest={heap_largest/1024:.1f} KiB')

    slab_need = ((len(payload) + 0x20000 + 0xffff) & ~0xffff)
    raw_ptr, _ = nano.call(FN_HEAP_ALLOC, slab_need, 2)
    if raw_ptr == 0:
        raise RuntimeError(f'hb_os_alloc(0x{slab_need:x}) returned NULL')
    slab = (raw_ptr + 0xfff) & ~0xfff
    print(f'Allocated OS heap slab: raw=0x{raw_ptr:08x}, aligned=0x{slab:08x} ({slab_need/1024:.0f} KiB)')

    try:
        if slab < args.dst + len(payload) + 0x10000:
            raise RuntimeError(f'slab 0x{slab:08x} overlaps destination 0x{args.dst:08x}+0x{len(payload):x}')

        results_addr = slab + 0x0000
        stub_addr    = slab + 0x1000
        canary_addr  = slab + 0x2000
        args_addr    = slab + 0x3000
        stack_top    = slab + 0x3f00
        runner_addr  = slab + 0x4000
        stage_addr   = slab + 0x10000

        runner_bin = build_runner(runner_addr, dry=args.dry)
        print(f'Built runner ({len(runner_bin)} bytes) linked at 0x{runner_addr:08x} (dry={args.dry})')

        rargs = struct.pack('<8I',
                            results_addr, stub_addr, canary_addr, stage_addr,
                            len(payload), pay_crc, args.dst, stack_top)

        t0 = time.monotonic()
        nano.write(args_addr, rargs)
        nano.write(runner_addr, runner_bin)
        nano.write(stage_addr, payload)
        dt = time.monotonic() - t0
        print(f'Uploaded runner + payload ({len(payload)} B) in {dt:.2f}s')

        # Verify readback of runner and payload
        if nano.read(runner_addr, len(runner_bin)) != runner_bin:
            raise RuntimeError('runner readback mismatch')
        if hashlib.sha256(nano.read(stage_addr, len(payload))).digest() != hashlib.sha256(payload).digest():
            raise RuntimeError('payload readback SHA-256 mismatch')
        print('Readback verified 100% byte-identical.')

        if args.dry:
            ret, _ = nano.call(runner_addr | 1, a0=args_addr,
                               flush_addr=runner_addr, flush_len=len(runner_bin))
            res_raw = nano.read(results_addr, 19 * 4)
            fields = struct.unpack('<19I', res_raw)
            names = [
                'magic', 'verdict', 'ret', 'old_slot', 'after_slot',
                'img_size', 'img_crc', 'crc_after', 'canary_ok',
                'clidr', 'ccsidr0', 'ccsidr1', 'ccsidr2',
                'sctlr', 'cpacr_before', 'cpsr_svc', 'sp_svc', 'ttbr0', 'vbar'
            ]
            res = dict(zip(names, fields))
            print('=== DRY=1 RESULTS ===')
            for k, v in res.items():
                print(f'  {k:<14} = 0x{v:08x}')
            if res['magic'] != 0x4c425043 or res['verdict'] != 1:
                raise RuntimeError(f'DRY=1 FAILED: ret=0x{ret:x}, verdict=0x{res["verdict"]:x}')
            print('PASS DRY=1: Supervisor escalation, D-cache flush, canary, CRC, and jt[7] restore verified!')
        else:
            print('Executing DRY=0 real takeover... (USB disconnect expected)')
            nano.call(runner_addr | 1, a0=args_addr,
                      flush_addr=runner_addr, flush_len=len(runner_bin),
                      noreturn=True)
            print('Takeover sent.')
    finally:
        if args.dry:
            nano.call(FN_HEAP_DELETE, raw_ptr)
            print(f'Freed OS heap slab 0x{raw_ptr:08x}.')


if __name__ == '__main__':
    main()
