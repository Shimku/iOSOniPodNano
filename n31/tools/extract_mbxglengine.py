#!/usr/bin/env python3
"""
Extract a clean, standalone, relocatable ARMv6 MBXGLEngine Mach-O dylib from an
iOS 4.2.1 (iPod2,1 8C148) dyld_shared_cache_armv6 so iOS 4.3.5 / iOS 5.1.1 on
iPod nano 7G (N31) run natively GPU-accelerated on PowerVR MBX Lite hardware!
"""
import argparse
from pathlib import Path
import struct
import sys


def encode_uleb(v: int) -> bytes:
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def read_uleb(buf: bytes, p: int) -> tuple[int, int]:
    val = shift = 0
    while True:
        b = buf[p]
        p += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            break
        shift += 7
    return val, p


def read_sleb(buf: bytes, p: int) -> tuple[int, int]:
    val = shift = 0
    while True:
        b = buf[p]
        p += 1
        val |= (b & 0x7F) << shift
        shift += 7
        if not (b & 0x80):
            if b & 0x40:
                val |= -(1 << shift)
            break
    return val, p


def parse_binds(buf: bytes, is_lazy: bool) -> list[tuple[int, int, int, str, int, int]]:
    p = 0
    seg = off = lib = addend = 0
    typ = 1
    sym = ""
    out = []
    while p < len(buf):
        b = buf[p]
        p += 1
        op = b & 0xF0
        imm = b & 0x0F
        if op == 0x00:  # DONE
            if not is_lazy:
                break
        elif op == 0x10:
            lib = imm
        elif op == 0x20:
            lib, p = read_uleb(buf, p)
        elif op == 0x30:
            lib = -imm if imm else 0
        elif op == 0x40:
            end = buf.index(0, p)
            sym = buf[p:end].decode()
            p = end + 1
        elif op == 0x50:
            typ = imm
        elif op == 0x60:
            addend, p = read_sleb(buf, p)
        elif op == 0x70:
            seg = imm
            off, p = read_uleb(buf, p)
        elif op == 0x80:
            delta, p = read_sleb(buf, p)
            off = (off + delta) & 0xFFFFFFFF
        elif op == 0x90:
            out.append((seg, off, lib, sym, typ, addend))
            off += 4
        elif op == 0xA0:
            delta, p = read_uleb(buf, p)
            out.append((seg, off, lib, sym, typ, addend))
            off += 4 + delta
        elif op == 0xB0:
            out.append((seg, off, lib, sym, typ, addend))
            off += 4 + imm * 4
        elif op == 0xC0:
            cnt, p = read_uleb(buf, p)
            skip, p = read_uleb(buf, p)
            for _ in range(cnt):
                out.append((seg, off, lib, sym, typ, addend))
                off += 4 + skip
        else:
            raise RuntimeError(f"Unknown bind opcode 0x{b:02x}")
    return out


def encode_rebases(seg_idx: int, offsets: list[int]) -> bytes:
    out = bytearray()
    out.append(0x10 | 1)  # REBASE_OPCODE_SET_TYPE_IMM (POINTER=1)
    for off in sorted(offsets):
        out.append(0x20 | seg_idx)  # REBASE_OPCODE_SET_SEGMENT_AND_OFFSET_ULEB
        out.extend(encode_uleb(off))
        out.append(0x50 | 1)  # REBASE_OPCODE_DO_REBASE_IMM_TIMES (1)
    out.append(0x00)  # REBASE_OPCODE_DONE
    while len(out) & 3:
        out.append(0)
    return bytes(out)


def encode_binds(entries: list[tuple[int, int, int, str, int, int]]) -> bytes:
    out = bytearray()
    out.append(0x50 | 1)  # BIND_OPCODE_SET_TYPE_IMM (POINTER=1)
    for seg, off, lib, sym, typ, addend in entries:
        assert typ == 1 and addend == 0
        if lib < 16:
            out.append(0x10 | lib)
        else:
            out.append(0x20)
            out.extend(encode_uleb(lib))
        out.append(0x40)  # SET_SYMBOL_TRAILING_FLAGS_IMM (flags=0)
        out.extend(sym.encode() + b"\0")
        out.append(0x70 | seg)  # SET_SEGMENT_AND_OFFSET_ULEB
        out.extend(encode_uleb(off))
        out.append(0x90)  # DO_BIND
    out.append(0x00)  # DONE
    while len(out) & 3:
        out.append(0)
    return bytes(out)


def extract_mbxglengine(dsc_path: Path, out_path: Path) -> None:
    with open(dsc_path, "rb") as f:
        hdr = f.read(0x100)
        magic = hdr[:16].rstrip(b"\0").decode()
        if not magic.startswith("dyld_v1"):
            raise RuntimeError(f"Unexpected DSC magic: {magic!r}")
        moff, mcnt, ioff, icnt = struct.unpack_from("<4I", hdr, 16)
        f.seek(moff)
        maps = [struct.unpack("<QQQII", f.read(32)) for _ in range(mcnt)]

        def vm_to_foff(vm: int) -> int:
            for mvm, msz, mfo, _, _ in maps:
                if mvm <= vm < mvm + msz:
                    return mfo + (vm - mvm)
            raise RuntimeError(f"VM 0x{vm:08x} not in cache maps")

        f.seek(ioff)
        imgs = [struct.unpack("<QQQII", f.read(32)) for _ in range(icnt)]
        target_vm = None
        for addr, _, _, poff, _ in imgs:
            f.seek(poff)
            name = f.read(256).split(b"\0", 1)[0].decode()
            if name == "/System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle/MBXGLEngine":
                target_vm = addr
                break
        if target_vm is None:
            raise RuntimeError("MBXGLEngine not found in dyld_shared_cache")

        text_foff = vm_to_foff(target_vm)
        f.seek(text_foff)
        mhdr = f.read(28)
        mmagic, cputype, cpusub, filetype, ncmds, szcmds, mflags = struct.unpack("<7I", mhdr)
        assert mmagic == 0xFEEDFACE
        raw_cmds = bytearray(f.read(szcmds))

        # Locate segments & linkedit tables
        segs = {}
        dyld_info = None
        symtab = None
        dysymtab = None
        p = 0
        cmd_spans = []
        for idx in range(ncmds):
            cmd, cmdsize = struct.unpack_from("<2I", raw_cmds, p)
            cmd_spans.append((cmd, p, cmdsize))
            if cmd == 1:
                sname, vm, vmsz, fo, fsz, maxp, initp, nsects, flg = struct.unpack_from("<16s8I", raw_cmds, p + 8)
                nm = sname.rstrip(b"\0").decode()
                segs[nm] = (p, vm, vmsz, fo, fsz, nsects)
            elif cmd in (0x22, 0x80000022):
                dyld_info = (p, struct.unpack_from("<10I", raw_cmds, p + 8))
            elif cmd == 0x2:
                symtab = (p, struct.unpack_from("<4I", raw_cmds, p + 8))
            elif cmd == 0xB:
                dysymtab = (p, struct.unpack_from("<18I", raw_cmds, p + 8))
            p += cmdsize

        _, text_vm, text_vmsz, _, text_fsz, _ = segs["__TEXT"]
        _, data_vm, data_vmsz, data_foff, data_fsz, _ = segs["__DATA"]
        assert text_vm == target_vm
        assert text_vmsz == text_fsz and data_vmsz == data_fsz

        f.seek(text_foff)
        text = bytearray(f.read(text_fsz))
        f.seek(data_foff)
        data = bytearray(f.read(data_fsz))

        # Parse bind + lazy_bind + export
        _, dvals = dyld_info
        f.seek(dvals[2])
        bind_raw = f.read(dvals[3])
        f.seek(dvals[6])
        lazy_raw = f.read(dvals[7])
        f.seek(dvals[8])
        export_raw = f.read(dvals[9])

        all_binds = parse_binds(bind_raw, False) + parse_binds(lazy_raw, True)
        bound_offsets = {off for seg, off, *_ in all_binds if seg == 1}

        # New contiguous layout: __TEXT @ 0x0, __DATA @ text_vmsz, __LINKEDIT @ text_vmsz + data_vmsz
        new_text_vm = 0
        new_data_vm = text_vmsz
        new_le_vm = text_vmsz + data_vmsz
        delta_text_to_data = (new_data_vm - new_text_vm) - (data_vm - text_vm)

        # 1. Adjust all verified ARM PC-relative __TEXT -> __DATA literal pool offsets
        code_ranges = [(0x1190, 0x1190 + 0x39A38), (0x3ABC8, 0x3ABC8 + 0x390), (0x3FD28, 0x3FD28 + 0x2D0)]
        lit_users = {}
        for s, e in code_ranges:
            for off in range(s, e, 4):
                insn = struct.unpack_from("<I", text, off)[0]
                if (insn & 0x0F7F0000) == 0x051F0000 and (insn >> 28) != 0xF:
                    u = (insn >> 23) & 1
                    imm12 = insn & 0xFFF
                    rd = (insn >> 12) & 0xF
                    lo = (off + 8 + imm12) if u else (off + 8 - imm12)
                    if 0x1190 <= lo < text_fsz and (lo & 3) == 0:
                        lit_users.setdefault(lo, []).append((off, rd))

        patched_lits = set()
        for lo, users in lit_users.items():
            val = struct.unpack_from("<I", text, lo)[0]
            for ioff, rd in users:
                for k in range(1, 20):
                    o2 = ioff + k * 4
                    if o2 >= text_fsz:
                        break
                    i2 = struct.unpack_from("<I", text, o2)[0]
                    pc2 = text_vm + o2 + 8
                    if ((i2 & 0x0FEF0FF0) == 0x008F0000 and (i2 & 0xF) == rd) or \
                       ((i2 & 0x0FE00FFF) == 0x0080000F and ((i2 >> 16) & 0xF) == rd) or \
                       ((i2 & 0x0FFF0FF0) == 0x079F0000 and (i2 & 0xF) == rd):
                        target = (pc2 + val) & 0xFFFFFFFF
                        if data_vm <= target < data_vm + data_vmsz:
                            patched_lits.add(lo)
                        break

        for lo in sorted(patched_lits):
            old_v = struct.unpack_from("<I", text, lo)[0]
            new_v = (old_v + delta_text_to_data) & 0xFFFFFFFF
            struct.pack_into("<I", text, lo, new_v)

        # 2. Relocate all internal pointers inside __DATA and record rebase offsets
        rebase_offsets = []
        for off in range(0, data_fsz, 4):
            if off in bound_offsets:
                struct.pack_into("<I", data, off, 0)
                continue
            v = struct.unpack_from("<I", data, off)[0]
            if text_vm <= v < text_vm + text_vmsz:
                struct.pack_into("<I", data, off, new_text_vm + (v - text_vm))
                rebase_offsets.append(off)
            elif data_vm <= v < data_vm + data_vmsz:
                struct.pack_into("<I", data, off, new_data_vm + (v - data_vm))
                rebase_offsets.append(off)
            elif (0x30000000 <= v < 0x37A38000) or (0x3E000000 <= v < 0x3EC0E000):
                raise RuntimeError(f"Unbound cache pointer @ __DATA+0x{off:x}: 0x{v:08x}")

        # 3. Build compact __LINKEDIT (rebase, eager bind, export, minimal symtab/strtab)
        new_rebase = encode_rebases(1, rebase_offsets)
        new_bind = encode_binds(all_binds)
        new_export = export_raw + b"\0" * ((4 - (len(export_raw) & 3)) & 3)

        # Copy and relocate nlist symbols + compacted string table
        _, (symoff, nsyms, stroff, _) = symtab
        _, dsys = dysymtab
        f.seek(symoff)
        raw_syms = f.read(nsyms * 12)
        new_strtab = bytearray(b"\0")
        str_map = {}

        def intern_str(old_idx: int) -> int:
            if old_idx == 0:
                return 0
            if old_idx in str_map:
                return str_map[old_idx]
            f.seek(stroff + old_idx)
            s = f.read(256).split(b"\0", 1)[0]
            pos = len(new_strtab)
            new_strtab.extend(s + b"\0")
            str_map[old_idx] = pos
            return pos

        new_syms = bytearray()
        for i in range(nsyms):
            n_strx, n_type, n_sect, n_desc, n_val = struct.unpack_from("<IBBHI", raw_syms, i * 12)
            nsx = intern_str(n_strx)
            if (n_type & 0x0E) == 0x0E:  # N_SECT
                if text_vm <= n_val < text_vm + text_vmsz:
                    n_val = new_text_vm + (n_val - text_vm)
                elif data_vm <= n_val < data_vm + data_vmsz:
                    n_val = new_data_vm + (n_val - data_vm)
            new_syms.extend(struct.pack("<IBBHI", nsx, n_type, n_sect, n_desc, n_val))

        f.seek(dsys[12])
        new_indirect = f.read(dsys[13] * 4)
        while len(new_strtab) & 3:
            new_strtab.append(0)

        le = bytearray()
        le_base = new_le_vm
        rebase_foff = le_base + len(le)
        le.extend(new_rebase)
        bind_foff = le_base + len(le)
        le.extend(new_bind)
        export_foff = le_base + len(le)
        le.extend(new_export)
        sym_foff = le_base + len(le)
        le.extend(new_syms)
        ind_foff = le_base + len(le)
        le.extend(new_indirect)
        str_foff = le_base + len(le)
        le.extend(new_strtab)
        le_fsz = len(le)
        le_vmsz = (le_fsz + 0xFFF) & ~0xFFF

        # 4. Patch Mach-O header & load commands inside `text`
        # Clear MH_DYLIB_IN_CACHE (0x80000000) & MH_SPLIT_SEGS (0x20); keep MH_TWOLEVEL|MH_DYLDLINK|etc.
        new_mflags = (mflags & ~0x80000020)
        struct.pack_into("<7I", text, 0, mmagic, cputype, cpusub, filetype, ncmds, szcmds, new_mflags)

        for cmd, cp, csz in cmd_spans:
            if cmd == 1:
                sname, vm, vmsz, fo, fsz, maxp, initp, nsects, flg = struct.unpack_from("<16s8I", raw_cmds, cp + 8)
                nm = sname.rstrip(b"\0").decode()
                if nm == "__TEXT":
                    struct.pack_into("<4I", raw_cmds, cp + 24, new_text_vm, text_vmsz, 0, text_fsz)
                    for s in range(nsects):
                        so = cp + 56 + s * 68
                        addr, sz, off = struct.unpack_from("<3I", raw_cmds, so + 32)
                        struct.pack_into("<3I", raw_cmds, so + 32, new_text_vm + (addr - text_vm), sz, off)
                elif nm == "__DATA":
                    struct.pack_into("<4I", raw_cmds, cp + 24, new_data_vm, data_vmsz, new_data_vm, data_fsz)
                    for s in range(nsects):
                        so = cp + 56 + s * 68
                        addr, sz, off = struct.unpack_from("<3I", raw_cmds, so + 32)
                        new_addr = new_data_vm + (addr - data_vm)
                        new_off = (new_data_vm + (off - data_foff)) if off else 0
                        struct.pack_into("<3I", raw_cmds, so + 32, new_addr, sz, new_off)
                elif nm == "__LINKEDIT":
                    struct.pack_into("<4I", raw_cmds, cp + 24, new_le_vm, le_vmsz, new_le_vm, le_fsz)
            elif cmd in (0x22, 0x80000022):
                struct.pack_into(
                    "<10I", raw_cmds, cp + 8,
                    rebase_foff, len(new_rebase),
                    bind_foff, len(new_bind),
                    0, 0,
                    0, 0,
                    export_foff, len(new_export),
                )
            elif cmd == 0x2:
                struct.pack_into("<4I", raw_cmds, cp + 8, sym_foff, nsyms, str_foff, len(new_strtab))
            elif cmd == 0xB:
                d = list(dsys)
                d[12] = ind_foff
                d[14] = 0
                d[15] = 0
                d[16] = 0
                d[17] = 0
                struct.pack_into("<18I", raw_cmds, cp + 8, *d)

        text[28:28 + szcmds] = raw_cmds
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(bytes(text) + bytes(data) + bytes(le))
        print(
            f"Extracted standalone MBXGLEngine -> {out_path} "
            f"({out_path.stat().st_size} bytes; lits={len(patched_lits)}, "
            f"rebases={len(rebase_offsets)}, binds={len(all_binds)}, syms={nsyms})"
        )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dsc", type=Path, required=True, help="iOS 4.2.1 dyld_shared_cache_armv6")
    ap.add_argument("--out", type=Path, required=True, help="Output standalone MBXGLEngine dylib")
    args = ap.parse_args()
    extract_mbxglengine(args.dsc, args.out)


if __name__ == "__main__":
    main()
