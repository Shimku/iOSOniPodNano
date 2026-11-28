#!/usr/bin/env python3
"""
Fix HFS+ / HFSX catalog BSDInfo ownerID/groupID in a raw HFS+ disk image
without requiring root/sudo: sets root:wheel (0:0) everywhere except under
/private/var/mobile which gets mobile:mobile (501:501).
"""
import struct
import sys

def main():
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <raw.hfs>", file=sys.stderr)
        sys.exit(1)
    path = sys.argv[1]
    with open(path, "r+b") as f:
        f.seek(1024)
        vh = f.read(512)
        sig = vh[:2]
        assert sig in (b"H+", b"HX"), f"Bad HFS+ signature: {sig!r}"
        blksize = struct.unpack_from(">I", vh, 40)[0]
        cat_size = struct.unpack_from(">Q", vh, 272)[0]
        extents = [struct.unpack_from(">II", vh, 272 + 16 + i * 8) for i in range(8)]
        extents = [(s, c) for (s, c) in extents if c > 0]
        assert sum(c for _, c in extents) * blksize >= cat_size, "Catalog has overflow extents"

        # Read entire catalog into memory (usually 24 MiB)
        cat = bytearray()
        for start, cnt in extents:
            f.seek(start * blksize)
            cat += f.read(cnt * blksize)
        cat = cat[:cat_size]

        # B-tree header node (node 0): BTNodeDescriptor(14) + BTHeaderRec
        # treeDepth(2), rootNode(4), leafRecords(4), firstLeaf(4), lastLeaf(4),
        # nodeSize(2) @ 14+18=32, maxKeyLength(2) @ 34, totalNodes(4) @ 36
        node_size, _max_key, total_nodes = struct.unpack_from(">HHI", cat, 32)
        print(f"Catalog: blksize={blksize} node_size={node_size} total_nodes={total_nodes}")

        # Pass 1: collect parent CNID and name for all folder records to find /private/var/mobile
        folder_parent = {}  # cnid -> (parent_cnid, name)
        leaf_records = []   # (data_off, rec_type, parent_cnid, cnid)

        for n in range(total_nodes):
            base = n * node_size
            kind = cat[base + 8]
            if kind != 0xFF:  # kBTLeafNode
                continue
            num_recs = struct.unpack_from(">H", cat, base + 10)[0]
            for r in range(num_recs):
                rec_off = struct.unpack_from(">H", cat, base + node_size - 2 * (r + 1))[0]
                p = base + rec_off
                key_len = struct.unpack_from(">H", cat, p)[0]
                parent_id = struct.unpack_from(">I", cat, p + 2)[0]
                name_len = struct.unpack_from(">H", cat, p + 6)[0]
                name = cat[p + 8:p + 8 + name_len * 2].decode("utf-16-be", errors="replace")
                data_off = p + 2 + key_len
                if data_off & 1:
                    data_off += 1
                rec_type = struct.unpack_from(">H", cat, data_off)[0]
                if rec_type in (1, 2):  # kHFSPlusFolderRecord=1, kHFSPlusFileRecord=2
                    cnid = struct.unpack_from(">I", cat, data_off + 8)[0]
                    if rec_type == 1:
                        folder_parent[cnid] = (parent_id, name)
                    leaf_records.append((data_off, rec_type, parent_id, cnid))

        # Find CNID of /private/var/mobile (root folder CNID is 2)
        def find_child(pid, want):
            for cid, (p, nm) in folder_parent.items():
                if p == pid and nm == want:
                    return cid
            return None

        priv_id = find_child(2, "private")
        var_id = find_child(priv_id, "var") if priv_id else None
        mobile_id = find_child(var_id, "mobile") if var_id else None
        keychains_id = find_child(var_id, "Keychains") if var_id else None
        installd_id = find_child(var_id, "installd") if var_id else None
        db_id = find_child(var_id, "db") if var_id else None
        lsd_id = find_child(db_id, "lsd") if db_id else None
        print(f"CNIDs: private={priv_id} var={var_id} mobile={mobile_id} Keychains={keychains_id} installd={installd_id} lsd={lsd_id}")

        def is_under(target_id, pid, cid):
            if target_id is None:
                return False
            cur = cid if cid == target_id else pid
            seen = 0
            while cur and cur != 2 and seen < 64:
                if cur == target_id:
                    return True
                ent = folder_parent.get(cur)
                if not ent:
                    break
                cur = ent[0]
                seen += 1
            return False

        # Pass 2: rewrite BSDInfo (offset +32 in HFSPlusCatalogFolder/File:
        # +32 ownerID (u32), +36 groupID (u32); leave +40 flags/fileMode/special untouched!)
        fixed_root = 0
        fixed_mobile = 0
        fixed_secd = 0
        fixed_instd = 0
        for data_off, rec_type, parent_id, cnid in leaf_records:
            if is_under(mobile_id, parent_id, cnid) or is_under(lsd_id, parent_id, cnid):
                uid, gid = 501, 501
                fixed_mobile += 1
            elif is_under(keychains_id, parent_id, cnid):
                uid, gid = 64, 64  # _securityd:_securityd (required for keychain-2.db!)
                fixed_secd += 1
            elif is_under(installd_id, parent_id, cnid):
                uid, gid = 33, 33  # _installd:_installd (required on iOS 9+!)
                fixed_instd += 1
            else:
                uid, gid = 0, 0
                fixed_root += 1
            struct.pack_into(">II", cat, data_off + 32, uid, gid)

        print(f"Updated {fixed_root} records -> 0:0 (root:wheel), {fixed_mobile} -> 501:501 (mobile), {fixed_secd} -> 64:64 (_securityd), {fixed_instd} -> 33:33 (_installd)")

        # Write catalog back to extents
        pos = 0
        for start, cnt in extents:
            nbytes = min(cnt * blksize, len(cat) - pos)
            if nbytes <= 0:
                break
            f.seek(start * blksize)
            f.write(cat[pos:pos + nbytes])
            pos += nbytes
        f.flush()
    print("Done!")

if __name__ == "__main__":
    main()
