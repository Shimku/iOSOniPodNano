"""Host-side tests for iPod discovery on Linux/Windows and the release installer.

Run with: python3 -m unittest discover -s tests
No iPod, IPSW or release download is needed.
"""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "n31" / "tools"))
import ipod_vol  # noqa: E402
import install_release  # noqa: E402


def _fake_ipod(root: Path) -> Path:
    (root / "iPod_Control").mkdir(parents=True)
    return root


class LinuxMountsTest(unittest.TestCase):
    def test_parse_keeps_fat_and_hfs_only(self):
        text = (
            "/dev/nvme0n1p2 / ext4 rw 0 0\n"
            "proc /proc proc rw 0 0\n"
            "/dev/sdb2 /media/me/My\\040iPod vfat rw,uid=1000 0 0\n"
            "/dev/sdc1 /media/me/IPOD hfsplus rw 0 0\n"
            "/dev/sdd1 /mnt/usb ntfs3 rw 0 0\n"
        )
        got = ipod_vol.parse_linux_mounts(text)
        self.assertEqual(got, [
            ("/dev/sdb2", Path("/media/me/My iPod"), "FAT32"),
            ("/dev/sdc1", Path("/media/me/IPOD"), "HFS+"),
        ])

    def test_find_only_returns_ipod_looking_mounts(self):
        with tempfile.TemporaryDirectory() as d:
            ipod = _fake_ipod(Path(d) / "IPOD")
            other = Path(d) / "STICK"
            other.mkdir()
            (ipod / "iOS").mkdir()
            (ipod / "iOS" / "iOS 3.img").write_bytes(b"x")
            text = f"/dev/sdx1 {ipod} vfat rw 0 0\n/dev/sdy1 {other} vfat rw 0 0\n"
            vols = ipod_vol._find_ipod_volumes_linux(text)
        self.assertEqual(len(vols), 1)
        self.assertEqual(vols[0]["dev"], "/dev/sdx1")
        self.assertEqual(vols[0]["fs_type"], "FAT32")
        self.assertEqual([p.name for p in vols[0]["images"]], ["iOS 3.img"])

    def test_windows_drive_letter_spec(self):
        vols = [{"mount": Path("E:/"), "name": "IPOD", "dev": "E:", "whole_disk": "E:", "uuid": ""}]
        with mock.patch.object(ipod_vol, "_host_os", return_value="Windows"):
            for spec in ("e", "E:", "E:\\", "e:/"):
                self.assertIs(ipod_vol._match_volume(vols, spec), vols[0], spec)
            self.assertIsNone(ipod_vol._match_volume(vols, "F:"))


class InstallReleaseTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.ipod = _fake_ipod(self.root / "IPOD")
        self.img = os.urandom(300_000)
        self.kernel = os.urandom(5_000)
        self.zip = self.root / "iOS3.zip"
        with zipfile.ZipFile(self.zip, "w") as z:
            z.writestr("iOS/iOS 3.img", self.img)
            z.writestr("iOS/xnu_ios.bin", self.kernel)
            z.writestr("__MACOSX/iOS/._iOS 3.img", b"junk")
            z.writestr("iOS/notes.txt", b"not copied")
        vol = {"mount": self.ipod, "fs_type": "FAT32", "free_bytes": 10 << 30,
               "dev": "/dev/sdx1", "whole_disk": "/dev/sdx", "name": "IPOD", "uuid": ""}
        self.patches = [
            mock.patch.object(ipod_vol, "select_ipod_volume", return_value=vol),
            mock.patch.object(ipod_vol, "clean_unmount"),
            mock.patch.object(ipod_vol, "FAT32_SPLIT_BYTES", 128 * 1024),
            mock.patch.object(install_release, "FAT32_MAX_FILE", 256 * 1024),
            mock.patch("builtins.print"),
        ]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in self.patches:
            p.stop()
        self.tmp.cleanup()

    def test_no_split_when_file_fits_fat32(self):
        self.assertEqual(install_release.plan_parts("iOS 3.img", 200 * 1024, "FAT32"), [("iOS 3.img", 0, 200 * 1024)])
        self.assertEqual(len(install_release.plan_parts("iOS 3.img", 300 * 1024, "HFS+")), 1)

    def test_release_files_filters_zip(self):
        names = sorted(s.name for s in install_release.release_files(self.zip))
        self.assertEqual(names, ["iOS 3.img", "xnu_ios.bin"])

    def test_copies_splits_and_verifies(self):
        self.assertEqual(install_release.main([str(self.zip)]), 0)
        ios = self.ipod / "iOS"
        parts = [ios / "iOS 3.img", ios / "iOS 3.img.1", ios / "iOS 3.img.2"]
        self.assertTrue(all(p.is_file() for p in parts))
        self.assertEqual(b"".join(p.read_bytes() for p in parts), self.img)
        self.assertEqual((ios / "xnu_ios.bin").read_bytes(), self.kernel)
        self.assertFalse(list(ios.glob("*.partial")))
        self.assertFalse((ios / "notes.txt").exists())
        ipod_vol.clean_unmount.assert_called_once()
        # Installed images are found again through the normal split-aware helpers.
        self.assertEqual(ipod_vol.image_total_bytes(ios / "iOS 3.img"), len(self.img))

    def test_second_run_leaves_identical_files_alone(self):
        install_release.main([str(self.zip), "--no-eject"])
        before = {p.name: p.stat().st_mtime_ns for p in (self.ipod / "iOS").iterdir()}
        install_release.main([str(self.zip), "--no-eject"])
        after = {p.name: p.stat().st_mtime_ns for p in (self.ipod / "iOS").iterdir()}
        self.assertEqual(before, after)

    def test_refuses_when_retailos_reserve_would_be_used(self):
        vol = ipod_vol.select_ipod_volume.return_value
        vol["free_bytes"] = ipod_vol.RETAIL_RESERVE_BYTES + 1000
        self.assertEqual(install_release.main([str(self.zip)]), 1)
        self.assertFalse((self.ipod / "iOS").exists())

    def test_unzipped_folder_works_too(self):
        folder = self.root / "unzipped"
        with zipfile.ZipFile(self.zip) as z:
            z.extractall(folder)
        self.assertEqual(install_release.main([str(folder), "--no-eject"]), 0)
        got = hashlib.sha256(b"".join(
            (self.ipod / "iOS" / n).read_bytes() for n in ("iOS 3.img", "iOS 3.img.1", "iOS 3.img.2"))).hexdigest()
        self.assertEqual(got, hashlib.sha256(self.img).hexdigest())


if __name__ == "__main__":
    unittest.main()
