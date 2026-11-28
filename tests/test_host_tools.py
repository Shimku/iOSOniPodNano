"""Host-side checks for pure Python helpers. No iPod, IPSW, or Apple toolchain needed.

Run: python3 -m unittest discover -s tests -v
"""
import importlib.util
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "n31" / "tools"))

import ipod_vol  # noqa: E402


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


pack_bundle = load_module("pack_bundle", ROOT / "n31" / "xboot" / "pack_bundle.py")


class ImageNames(unittest.TestCase):
    def test_normalize(self):
        for raw in ("435", "4.3", "4.3.5", " 4.3.5 "):
            self.assertEqual(ipod_vol.normalize_os_ver(raw), "4.3.5")
        self.assertEqual(ipod_vol.normalize_os_ver("6"), "6")

    def test_xnu_ver_token(self):
        self.assertEqual(ipod_vol.xnu_ios_ver_int("4.3.5"), "435")
        self.assertEqual(ipod_vol.xnu_ios_ver_int("10"), "10")

    def test_image_names(self):
        self.assertEqual(ipod_vol.ipod_img_name("3"), "iOS 3.img")
        self.assertEqual(ipod_vol.ipod_img_name("435"), "iOS 4.3.5.img")
        self.assertEqual(ipod_vol.build_img_name("3"), "ios3.img")
        self.assertEqual(ipod_vol.build_img_name("4.3.5"), "ios_4_3_5.img")

    def test_legacy_names_unique_and_first_is_canonical(self):
        for v in ("1", "3", "4.3.5", "10"):
            names = ipod_vol.legacy_img_names(v)
            self.assertEqual(names[0], ipod_vol.ipod_img_name(v))
            self.assertEqual(len(names), len(set(names)))


class ImageFiles(unittest.TestCase):
    def test_split_parts_and_total(self):
        with tempfile.TemporaryDirectory() as d:
            base = Path(d) / "iOS 6.img"
            base.write_bytes(b"a" * 10)
            Path(f"{base}.1").write_bytes(b"b" * 5)
            Path(f"{base}.3").write_bytes(b"c")  # gap: .2 missing, so .3 is ignored
            self.assertEqual([p.name for p in ipod_vol.image_part_paths(base)],
                             ["iOS 6.img", "iOS 6.img.1"])
            self.assertEqual(ipod_vol.image_total_bytes(base), 15)

    def test_resolve_and_list(self):
        with tempfile.TemporaryDirectory() as d:
            mount = Path(d)
            (mount / "iOS").mkdir()
            (mount / "iOS" / "iOS 3.img").write_bytes(b"x")
            (mount / "iOS" / "._iOS 3.img").write_bytes(b"x")  # macOS resource fork
            (mount / "ios6.img").write_bytes(b"x")              # legacy root location
            (mount / "notes.img").write_bytes(b"x")
            self.assertEqual(ipod_vol.resolve_ipod_img(mount, "3"), mount / "iOS" / "iOS 3.img")
            self.assertEqual(ipod_vol.resolve_ipod_img(mount, "6"), mount / "ios6.img")
            self.assertIsNone(ipod_vol.resolve_ipod_img(mount, "9"))
            names = [p.name for p in ipod_vol.list_installed_images(mount)]
            self.assertEqual(names, ["iOS 3.img", "ios6.img"])

    def test_parse_size(self):
        self.assertEqual(ipod_vol.parse_size_mb("4G"), 4096)
        self.assertEqual(ipod_vol.parse_size_mb("4.5g"), 4608)
        self.assertEqual(ipod_vol.parse_size_mb("2048M"), 2048)
        self.assertEqual(ipod_vol.parse_size_mb("6144"), 6144)
        for bad in ("100M", "lots", "4T"):
            with self.assertRaises(ValueError):
                ipod_vol.parse_size_mb(bad)


class BundleLayout(unittest.TestCase):
    def test_boot_args_layout(self):
        """CommandLine sits at offset 56 of boot_args. The iOS NanoApp rewrites
        boot args in place at that offset, so this must not move."""
        ba = pack_bundle.build_boot_args(0x0A000000, 0x80123000, 0x4000, "rd=disk0 serial=3")
        self.assertEqual(len(ba), 56 + 256)
        rev, ver, virt, phys, mem, top = struct.unpack_from("<2H4I", ba, 0)
        self.assertEqual((rev, ver), (1, 2))
        self.assertEqual((virt, phys, mem, top),
                         (pack_bundle.VIRT_BASE, pack_bundle.PHYS_BASE, pack_bundle.MEM_SIZE, 0x0A000000))
        width, height = struct.unpack_from("<2I", ba, 4 + 16 + 12)
        self.assertEqual((width, height), (240, 432))
        self.assertEqual(ba[56:56 + 17], b"rd=disk0 serial=3")
        self.assertEqual(ba[56 + 17], 0)

    def test_boot_args_truncates_long_cmdline(self):
        ba = pack_bundle.build_boot_args(0, 0, 0, "x" * 400)
        self.assertEqual(len(ba), 56 + 256)

    def test_memory_map_fits_below_framebuffer(self):
        self.assertLessEqual(pack_bundle.PHYS_BASE + pack_bundle.MEM_SIZE, pack_bundle.FB_PHYS)
        self.assertEqual(pack_bundle.align_up(0x1001, 0x1000), 0x2000)

    def test_device_tree_serializes(self):
        dt = pack_bundle.build_device_tree()
        self.assertIsInstance(dt, (bytes, bytearray))
        self.assertGreater(len(dt), 64)
        self.assertEqual(len(dt) % 4, 0)
        dt_rd = pack_bundle.build_device_tree(0x09000000, 0x100000)
        self.assertIn(b"RAMDisk", dt_rd)


if __name__ == "__main__":
    unittest.main()
