"""Shared IPSW auto-downloader, path resolver, and MBXGLEngine extractor for N31 rootfs builders."""
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

IOS421_IPSW_NAME = "iPod2,1_4.2.1_8C148_Restore.ipsw"
IOS421_IPSW_URL = "https://secure-appldnld.apple.com/iPhone4/061-9855.20101122.Lrft6/iPod2,1_4.2.1_8C148_Restore.ipsw"
IOS421_DMG_NAME = "038-0014-002.dmg"
IOS421_VFDECRYPT_KEY = "519ec112b4af0a65eab6ea65b222c5b7f605ce52ad9195640e3309de58dd54ab0a0c9607"


def default_ipsw_path(repo: Path, filename: str) -> Path:
    """Prefer build/ipsw/<filename>, reusing ../ipsw/<filename> if already cached locally."""
    local = repo / "build" / "ipsw" / filename
    if local.exists():
        return local
    sibling = repo.parent / "ipsw" / filename
    if sibling.exists():
        return sibling
    return local


def ensure_ipsw(path: Path, url: str) -> Path:
    """Return `path` if it exists; otherwise download from `url` atomically via curl."""
    path = Path(path)
    if path.exists() and path.stat().st_size > 1024 * 1024:
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_suffix(path.suffix + ".part")
    print(f"[download] {path.name} <- {url}")
    subprocess.run(
        ["curl", "-fL", "--retry", "3", "--continue-at", "-", "-o", str(part), url],
        check=True,
    )
    part.replace(path)
    return path


def ensure_mbxglengine_from_ios421(repo: Path, build: Path) -> Path:
    """Ensure build/MBXGLEngine exists (needed by iOS 4.3.5 - 10.3.4 GPU acceleration).

    Automatically downloads iPod2,1 iOS 4.2.1 IPSW and extracts MBXGLEngine from
    its dyld_shared_cache_armv6 if build/MBXGLEngine is not already present.
    """
    out = build / "MBXGLEngine"
    if out.exists() and out.stat().st_size > 100_000:
        return out
    vfdecrypt = build / "vfdecrypt"
    if not vfdecrypt.exists():
        build.mkdir(parents=True, exist_ok=True)
        subprocess.run(["cc", "-O2", str(repo / "n31/tools/vfdecrypt.c"), "-o", str(vfdecrypt)], check=True)
    ipsw = ensure_ipsw(default_ipsw_path(repo, IOS421_IPSW_NAME), IOS421_IPSW_URL)
    print("[gpu] Extracting PowerVR MBXGLEngine from iOS 4.2.1 IPSW (one-time)...")
    with tempfile.TemporaryDirectory(prefix="n31_mbx_extract_") as td:
        tdir = Path(td)
        enc_dmg = tdir / IOS421_DMG_NAME
        dec_dmg = tdir / "ios421_dec.dmg"
        mnt = tdir / "mnt"
        mnt.mkdir()
        with zipfile.ZipFile(ipsw) as zf:
            zf.extract(IOS421_DMG_NAME, tdir)
        subprocess.run([str(vfdecrypt), str(enc_dmg), str(dec_dmg), IOS421_VFDECRYPT_KEY], check=True)
        subprocess.run(
            ["hdiutil", "attach", "-nobrowse", "-readonly", "-mountpoint", str(mnt), str(dec_dmg)],
            check=True,
        )
        try:
            dsc = mnt / "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6"
            subprocess.run(
                [sys.executable, str(repo / "n31/tools/extract_mbxglengine.py"),
                 "--dsc", str(dsc), "--out", str(out)],
                check=True,
            )
        finally:
            subprocess.run(["hdiutil", "detach", str(mnt)], check=False)
    return out
