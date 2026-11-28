#!/usr/bin/env python3
"""
Pack an N31 XNU mach_kernel (+ optional HFS+ ramdisk) and synthesized Apple
DeviceTree + boot_args into a flat self-loading ARMv7 bundle (loadable at
0x09e00000 in both NanoEmu and real Nano 7 U-Boot DFU).
"""
import argparse
import os
import struct
import subprocess
import sys

PHYS_BASE = 0x08000000
VIRT_BASE = 0x80000000
MEM_SIZE  = 0x03e00000  # 62 MiB managed by XNU (1 MiB aligned! 0x08000000..0x0bdfffff)
FB_PHYS   = 0x0be00000  # 405 KiB LCD FB at 0x0be00000..0x0be65400; 512 KiB NAND manifest at 0x0be80000..0x0befffff
LCD_W     = 240
LCD_H     = 432
LCD_BPP   = 32

MH_MAGIC = 0xFEEDFACE
LC_SEGMENT = 0x1
LC_SYMTAB = 0x2
LC_UNIXTHREAD = 0x5

STUB_AREA = 0x400  # XBOT header starts at offset 0x400

def align_up(v, a):
    return (v + a - 1) & ~(a - 1)

def strip_linkedit_header(text_bytes):
    """Zero __LINKEDIT vmsize/filesize and LC_SYMTAB in the in-memory __TEXT Mach-O header
    copy so XNU reclaims ~988 KiB of wired symbol memory into vm_page_bootstrap free RAM."""
    buf = bytearray(text_bytes)
    magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags = struct.unpack_from("<7I", buf, 0)
    if magic != MH_MAGIC:
        return text_bytes
    off = 28
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", buf, off)
        if cmd == LC_SEGMENT:
            segname_raw = bytes(buf[off + 8:off + 24])
            segname = segname_raw.split(b"\x00", 1)[0].decode("ascii", errors="replace")
            if segname == "__LINKEDIT":
                # struct segment_command: vmaddr(+24), vmsize(+28), fileoff(+32), filesize(+36)
                struct.pack_into("<3I", buf, off + 28, 0, 0, 0)
        elif cmd == LC_SYMTAB:
            # struct symtab_command: symoff(+8), nsyms(+12), stroff(+16), strsize(+20)
            struct.pack_into("<4I", buf, off + 8, 0, 0, 0, 0)
        off += cmdsize
    return bytes(buf)

def parse_macho(data):
    magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags = struct.unpack_from("<7I", data, 0)
    if magic != MH_MAGIC:
        raise ValueError(f"Not a 32-bit little-endian Mach-O (magic=0x{magic:08x})")
    off = 28
    segments = []
    entry_va = None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, off)
        if cmd == LC_SEGMENT:
            segname_raw, vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<16s4I", data, off + 8)
            segname = segname_raw.split(b"\x00", 1)[0].decode("ascii", errors="replace")
            if vmsize > 0:
                segments.append((segname, vmaddr, vmsize, fileoff, filesize))
        elif cmd == LC_UNIXTHREAD:
            # flavor(4), count(4), r0..r15 (16*4), cpsr(4) -> PC is register 15 at +8+8+15*4
            flavor, count = struct.unpack_from("<2I", data, off + 8)
            regs = struct.unpack_from("<17I", data, off + 16)
            entry_va = regs[15]
        off += cmdsize
    if entry_va is None:
        raise ValueError("No LC_UNIXTHREAD entry point found")
    return segments, entry_va

class DTNode:
    def __init__(self, props, children=None):
        self.props = props  # list of (name_str, bytes_val)
        self.children = children or []

    def serialize(self):
        out = bytearray()
        out += struct.pack("<2I", len(self.props), len(self.children))
        for name, val in self.props:
            nb = name.encode("ascii")
            if len(nb) >= 32:
                raise ValueError(f"DT property name too long: {name}")
            out += nb + b"\x00" * (32 - len(nb))
            out += struct.pack("<I", len(val))
            out += val
            pad = (-len(val)) & 3
            if pad:
                out += b"\x00" * pad
        for ch in self.children:
            out += ch.serialize()
        return bytes(out)

def build_device_tree(ramdisk_pa=0, ramdisk_len=0):
    mem_map_props = [
        ("name", b"memory-map\x00"),
    ]
    if ramdisk_pa and ramdisk_len:
        mem_map_props.append(("RAMDisk", struct.pack("<2I", ramdisk_pa, ramdisk_len)))

    memory_map = DTNode(mem_map_props)

    chosen = DTNode([
        ("name", b"chosen\x00"),
        ("firmware-version", b"xboot-n31-0.1\x00"),
        ("debug-enabled", struct.pack("<I", 1)),
        ("unique-chip-id", struct.pack("<Q", 0x00000123456789AB)),
        ("die-id", struct.pack("<Q", 0x00000123456789AB)),
        ("chip-id", struct.pack("<I", 0x8720)),
        ("board-id", struct.pack("<I", 0)),
        ("security-domain", struct.pack("<I", 1)),
        ("production-status", struct.pack("<I", 1)),
        ("display-scale", struct.pack("<I", 1)),
        ("display-rotation", struct.pack("<I", 0)),
        ("random-seed", os.urandom(64)),
        ("memory-map", b""),
    ], children=[memory_map])

    cpu0 = DTNode([
        ("name", b"cpu0\x00"),
        ("device_type", b"cpu\x00"),
        ("compatible", b"ARM,Cortex-A5\x00"),
        ("reg", struct.pack("<I", 0)),
        ("timebase-frequency", struct.pack("<I", 1000000)),
        ("clock-frequency", struct.pack("<I", 342000000)),
        ("bus-frequency", struct.pack("<I", 133000000)),
    ])

    cpus = DTNode([
        ("name", b"cpus\x00"),
        ("#address-cells", struct.pack("<I", 1)),
        ("#size-cells", struct.pack("<I", 0)),
    ], children=[cpu0])

    bluetooth = DTNode([
        ("name", b"bluetooth\x00"),
        ("compatible", b"bluetooth,bcm2076\x00"),
        ("local-mac-address", bytes([0x00, 0x1e, 0xc2, 0x31, 0x07, 0x01])),
        ("transport-encoding", struct.pack("<I", 1)),
        ("transport-speed", struct.pack("<I", 750000)),
    ])

    uart1 = DTNode([
        ("name", b"uart1\x00"),
        ("compatible", b"uart,s5l8740x\x00"),
    ], children=[bluetooth])

    wlan = DTNode([
        ("name", b"wlan\x00"),
        ("compatible", b"wlan,bcm4329\x00"),
        ("local-mac-address", bytes([0x00, 0x1e, 0xc2, 0x31, 0x07, 0x02])),
    ])

    arm_io = DTNode([
        ("name", b"arm-io\x00"),
        ("device_type", b"arm-io\x00"),
        ("compatible", b"arm-io,s5l8740x\x00"),
        ("#address-cells", struct.pack("<I", 1)),
        ("#size-cells", struct.pack("<I", 1)),
        ("clock-frequencies", struct.pack("<2I", 133000000, 24000000)),
    ], children=[uart1, wlan])

    product = DTNode([
        ("name", b"product\x00"),
        ("udid-version", struct.pack("<I", 1)),
    ])

    root = DTNode([
        ("name", b"device-tree\x00"),
        ("model", b"iPod2,1\x00"),
        ("compatible", b"N72AP\x00N31AP\x00AppleARM\x00"),
        ("product-name", b"iPod touch\x00"),
        ("serial-number", b"N31XNU000001\x00"),
        ("model-number", b"MD481\x00"),
        ("region-info", b"LL/A\x00"),
        ("config-number", b"\x00"),
        ("clock-frequency", struct.pack("<I", 24000000)),
        ("#address-cells", struct.pack("<I", 1)),
        ("#size-cells", struct.pack("<I", 1)),
    ], children=[chosen, cpus, arm_io, product])

    return root.serialize()

def build_boot_args(top_pa, dt_va, dt_len, cmdline):
    cmd_b = cmdline.encode("ascii")[:255]
    cmd_b += b"\x00" * (256 - len(cmd_b))
    # struct boot_args (32-bit ARM):
    # H Revision, H Version, I virtBase, I physBase, I memSize, I topOfKernelData,
    # 6*I Video (baseAddr, display, rowBytes, width, height, depth),
    # I machineType, I deviceTreeP, I deviceTreeLength, 256s CommandLine
    return struct.pack(
        "<2H4I6I3I256s",
        1,              # Revision = kBootArgsRevision
        2,              # Version  = kBootArgsVersion2
        VIRT_BASE,
        PHYS_BASE,
        MEM_SIZE,
        top_pa,
        FB_PHYS,        # v_baseAddr (PA)
        1,              # v_display (GRAPHICS_MODE)
        LCD_W * 4,      # v_rowBytes
        LCD_W,          # v_width
        LCD_H,          # v_height
        LCD_BPP,        # v_depth
        0,              # machineType
        dt_va,          # deviceTreeP (KVA!)
        dt_len,         # deviceTreeLength
        cmd_b,
    )

def compile_stub(stub_s, out_bin):
    obj = out_bin + ".o"
    elf = out_bin + ".elf"
    subprocess.check_call([
        "arm-none-eabi-gcc", "-mcpu=cortex-a5", "-marm", "-nostdlib",
        "-c", stub_s, "-o", obj
    ])
    subprocess.check_call([
        "arm-none-eabi-ld", "-e", "_xboot_start", "-Ttext=0x09e00000", obj, "-o", elf
    ])
    subprocess.check_call([
        "arm-none-eabi-objcopy", "-O", "binary", elf, out_bin
    ])
    with open(out_bin, "rb") as f:
        data = f.read()
    os.remove(obj)
    os.remove(elf)
    if len(data) > STUB_AREA:
        raise RuntimeError(f"xboot stub too large: {len(data)} > {STUB_AREA}")
    return data

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--ramdisk", default=None)
    ap.add_argument("--manifest", default=None)
    ap.add_argument("--bootargs", default="-v serial=3 debug=0x8 amfi_allow_any_signature=1 cs_enforcement_disable=1")
    ap.add_argument("--keep-syms", action="store_true", help="Keep ~988 KiB __LINKEDIT in DRAM (default strips to reclaim RAM)")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    here = os.path.dirname(os.path.abspath(__file__))
    stub = compile_stub(os.path.join(here, "stub.S"), args.out + ".stub.bin")
    os.remove(args.out + ".stub.bin")

    with open(args.kernel, "rb") as f:
        kdata = f.read()
    segments, entry_va = parse_macho(kdata)
    entry_pa = PHYS_BASE + (entry_va - VIRT_BASE)

    max_kpa = PHYS_BASE + 0x1000
    regions_plan = []  # list of (dst_pa, payload_bytes, zero_len, label)
    for segname, vmaddr, vmsize, fileoff, filesize in segments:
        if segname == "__LINKEDIT" and not args.keep_syms:
            print(f"  __LINKEDIT   STRIPPED (reclaimed {vmsize // 1024} KiB = {vmsize // 4096} free RAM pages!)")
            continue
        dst_pa = PHYS_BASE + (vmaddr - VIRT_BASE)
        seg_bytes = kdata[fileoff:fileoff + filesize]
        if segname == "__TEXT" and not args.keep_syms:
            seg_bytes = strip_linkedit_header(seg_bytes)
        zero_len = max(0, vmsize - filesize)
        regions_plan.append((dst_pa, seg_bytes, zero_len, segname))
        end_pa = dst_pa + vmsize
        if end_pa > max_kpa:
            max_kpa = end_pa

    # Place boot_args, DeviceTree, and optional RAMDisk right after kernel segments
    cur_pa = align_up(max_kpa, 0x1000)
    bootargs_pa = cur_pa
    cur_pa += 0x1000

    dt_pa = cur_pa
    dt_va = VIRT_BASE + (dt_pa - PHYS_BASE)

    ramdisk_bytes = b""
    ramdisk_pa = 0
    ramdisk_len = 0
    if args.ramdisk:
        with open(args.ramdisk, "rb") as f:
            ramdisk_bytes = f.read()
        # Placeholder DT size estimate to place ramdisk after DT
        tmp_dt = build_device_tree(0x08800000, len(ramdisk_bytes))
        ramdisk_pa = align_up(dt_pa + len(tmp_dt), 0x1000)
        ramdisk_len = align_up(len(ramdisk_bytes), 0x1000)
        dt_bytes = build_device_tree(ramdisk_pa, ramdisk_len)
        assert dt_pa + len(dt_bytes) <= ramdisk_pa
        top_pa = align_up(ramdisk_pa + ramdisk_len, 0x4000)
    else:
        dt_bytes = build_device_tree(0, 0)
        top_pa = align_up(dt_pa + len(dt_bytes), 0x4000)

    bootargs_bytes = build_boot_args(top_pa, dt_va, len(dt_bytes), args.bootargs)

    regions_plan.append((bootargs_pa, bootargs_bytes, 0x1000 - len(bootargs_bytes), "boot_args"))
    regions_plan.append((dt_pa, dt_bytes, 0, "DeviceTree"))
    if ramdisk_bytes:
        regions_plan.append((ramdisk_pa, ramdisk_bytes, ramdisk_len - len(ramdisk_bytes), "RAMDisk"))
    if args.manifest:
        with open(args.manifest, "rb") as f:
            mbytes = f.read()
        if len(mbytes) > 0x00080000:
            raise ValueError(f"NAND manifest too large ({len(mbytes)} > 524288)")
        regions_plan.append((0x0be80000, mbytes, 0, "NANDManifest"))

    # Layout bundle: [0..0x200 stub] [0x200.. header + region table] [payloads...]
    header_size = 20 + 16 * len(regions_plan)
    payload_start = align_up(STUB_AREA + header_size, 16)

    out = bytearray(payload_start)
    out[0:len(stub)] = stub

    table_entries = []
    for dst_pa, pbytes, zlen, label in regions_plan:
        src_off = len(out)
        out += pbytes
        # Keep 4-byte aligned offsets in bundle
        pad = (-len(out)) & 3
        if pad:
            out += b"\x00" * pad
        table_entries.append((dst_pa, src_off, len(pbytes), zlen))
        print(f"  {label:12s} dst=0x{dst_pa:08x} copy=0x{len(pbytes):07x} zero=0x{zlen:06x} (bundle+0x{src_off:07x})")

    hdr = struct.pack("<5I", 0x544F4258, entry_pa, bootargs_pa, top_pa, len(table_entries))
    for e in table_entries:
        hdr += struct.pack("<4I", *e)
    out[STUB_AREA:STUB_AREA + len(hdr)] = hdr

    with open(args.out, "wb") as f:
        f.write(out)

    print(f"\nBuilt {args.out} ({len(out)} bytes, {len(out)/1048576:.2f} MiB)")
    print(f"  entry_pa=0x{entry_pa:08x} bootargs_pa=0x{bootargs_pa:08x} dt_pa=0x{dt_pa:08x} top_pa=0x{top_pa:08x}")
    if ramdisk_pa:
        print(f"  ramdisk_pa=0x{ramdisk_pa:08x} len=0x{ramdisk_len:08x}")

if __name__ == "__main__":
    main()
