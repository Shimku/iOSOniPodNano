#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the real Sailfish OS image for the Sailfish tile on this Mac:
# images/iPod/Sailfish/sailfish.sqfs. Two inputs:
# - Jolla's Sailfish OS 1.1.6.27 packages (armv7hl, the last release built
#   without NEON): downloaded here from Jolla's public repository,
#   releases.jolla.com (the 1.1.6.27 release and its jolla-apps
#   repository), and checked against the SHA-256 in rpms.lock (367
#   packages, about 116 MB). Many are Jolla's closed software
#   (Silica, the Jolla home screen, Jolla's apps): they are NOT in this
#   kit, only downloaded on this Mac for your own iPod.
# - sfreal-nano.tar.xz (in this folder, 0.1 MB): our start script, touch
#   fix, app starter, wallpaper, D-Bus rule, and the open zlib and libpng
#   rebuilt without NEON from Jolla's source packages (SOURCES.txt).
# mksfreal.py puts them into one read-only squashfs file (about 171 MB).
#
#   sh mac/make-sfos-real-image.sh                make the image
#   sh mac/make-sfos-real-image.sh --tools        only check the tools
#   sh mac/make-sfos-real-image.sh --build-tools  make mksquashfs here from its
#                                  release source (as in sfos-extra)
#
# Needs mksquashfs 4.6 or later with lz4 (Homebrew, android-extra's or
# sfos-extra's tools/bin, or --build-tools), python3 3.9+ with lzma, curl.
# Writes only inside this folder: downloads in dl/, the image in
# images/iPod/Sailfish/, its check number in images/BUILT-SHA256SUMS.txt.
# The iPod is not touched (copy-sfos-real.sh does the copy).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
OUT="$KIT/images"
DL="$KIT/dl"
# (the Android kits' --build-tools also make mksquashfs: android-images-*/tools/bin)
for d in "$KIT/tools/bin" "$KIT/../sfos-extra/tools/bin" "$KIT/../android-extra/tools/bin" \
	"$KIT"/../android-images-*/tools/bin /usr/local/bin /opt/homebrew/bin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
PATH="$KIT/tools/bin:$PATH"
export PATH
die() { echo "STOPPED: $*"; exit 1; }

# --build-tools: release sources, each checked by its SHA-256 (the same
# files and numbers as android-extra's make-android-images.sh)
LZ4_URL=https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz
LZ4_SHA=537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b
SQ_URL=https://github.com/plougher/squashfs-tools/releases/download/4.6.1/squashfs-tools-4.6.1.tar.gz
SQ_SHA=94201754b36121a9f022a190c75f718441df15402df32c2b520ca331a107511c
sha256() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
get_src() { # URL SHA: download into tools/src, check, unpack
	f="$KIT/tools/src/$(basename "$1")"
	if [ ! -f "$f" ]; then
		curl -fL --retry 3 -o "$f.part" "$1" && mv "$f.part" "$f" || die "download of $1 failed"
	fi
	[ "$(sha256 "$f")" = "$2" ] || { rm -f "$f"; die "$(basename "$f"): SHA-256 does not match (download again)"; }
	(cd "$KIT/tools/src" && tar xf "$f") || die "unpacking $(basename "$f") failed"
}
if [ "${1:-}" = --build-tools ]; then
	command -v cc >/dev/null && command -v make >/dev/null || die "no compiler: xcode-select --install, then run this again"
	S="$KIT/tools/src"
	mkdir -p "$S" "$KIT/tools/bin" || die "cannot make $KIT/tools"
	get_src "$LZ4_URL" "$LZ4_SHA"; get_src "$SQ_URL" "$SQ_SHA"
	L="$S/lz4-1.10.0/lib"
	echo "== lz4 (static library)"
	make -C "$L" liblz4.a > "$S/lz4.log" 2>&1 || die "lz4 build failed: $S/lz4.log"
	echo "== mksquashfs 4.6.1 (gzip and lz4)"
	make -C "$S/squashfs-tools-4.6.1/squashfs-tools" mksquashfs GZIP_SUPPORT=1 LZ4_SUPPORT=1 XZ_SUPPORT=0 \
		LZO_SUPPORT=0 LZMA_XZ_SUPPORT=0 ZSTD_SUPPORT=0 EXTRA_CFLAGS="-std=gnu99 -I$L" EXTRA_LDFLAGS="-L$L" \
		> "$S/squashfs.log" 2>&1 || die "mksquashfs build failed: $S/squashfs.log"
	cp "$S/squashfs-tools-4.6.1/squashfs-tools/mksquashfs" "$KIT/tools/bin/" || die "copy failed"
	echo "made $KIT/tools/bin/mksquashfs"
	set -- --tools
fi

ok=1
command -v python3 >/dev/null || { echo "missing: python3 (xcode-select --install)"; ok=0; }
command -v curl >/dev/null || { echo "missing: curl"; ok=0; }
if command -v mksquashfs >/dev/null; then
	v=$(mksquashfs -version 2>/dev/null | sed -n 's/^mksquashfs version \([0-9.]*\).*/\1/p' | head -n 1)
	case "$v" in 4.[6-9]*|[5-9]*) ;; *) echo "mksquashfs $v: 4.6 or later needed (brew upgrade squashfs)"; ok=0 ;; esac
	# 4.6 lists the compressors in -help; 4.7 only in -help-section compression
	{ mksquashfs -help 2>&1; mksquashfs -help-section compression 2>&1; } | grep -q lz4 || { echo "this mksquashfs has no lz4"; ok=0; }
else
	echo "missing: mksquashfs (brew install squashfs, or sh mac/make-sfos-real-image.sh --build-tools)"; ok=0
fi
python3 -c 'import sys, lzma; sys.exit(sys.version_info < (3, 9))' 2>/dev/null || { echo "python3 3.9 or later with lzma needed"; ok=0; }
[ $ok = 1 ] || die "install what is missing, then run this again (a Mac without Homebrew: sh mac/make-sfos-real-image.sh --build-tools)"
echo "tools: python3 $(python3 -c 'import platform; print(platform.python_version())'), $(mksquashfs -version | head -n 1)"
[ "${1:-}" = --tools ] && { echo "SFOS_REAL_TOOLS_OK"; exit 0; }

[ "$(sha256 "$HERE/sfreal-nano.tar.xz")" = "$(cut -d' ' -f1 "$HERE/sfreal-nano.sha256")" ] || die "sfreal-nano.tar.xz is damaged; copy the folder again"
mkdir -p "$OUT/iPod/Sailfish" "$DL" || die "cannot make $OUT"
# Jolla's packages that an earlier sfos-real-extra kit next to this one
# downloaded are used again (mksfreal.py checks each against rpms.lock's
# SHA-256 and downloads any that does not match)
here_dl=$(cd "$DL" && pwd -P)
n=0
for old in "$KIT"/../sfos-real-extra-*/dl; do
	[ -d "$old" ] && [ "$(cd "$old" && pwd -P)" != "$here_dl" ] || continue
	for f in "$old"/*.rpm; do
		[ -f "$f" ] && [ ! -f "$DL/${f##*/}" ] || continue
		{ ln "$f" "$DL/" 2>/dev/null || cp "$f" "$DL/"; } && n=$((n + 1))
	done
done
[ $n -gt 0 ] && echo "  reusing $n Jolla packages downloaded before"
rm -f "$OUT/BUILT-SHA256SUMS.txt"
echo "== Sailfish OS 1.1.6.27 image: about 116 MB of Jolla packages to download from releases.jolla.com the first time (only new ones after an earlier kit)"
MKSQUASHFS=$(command -v mksquashfs) python3 "$HERE/mksfreal.py" "$DL" "$OUT/iPod/Sailfish/sailfish.sqfs.part" \
	|| die "making the image failed (the text above says why)"
mv -f "$OUT/iPod/Sailfish/sailfish.sqfs.part" "$OUT/iPod/Sailfish/sailfish.sqfs" || die "move failed"
(cd "$OUT" && shasum -a 256 iPod/Sailfish/sailfish.sqfs) > "$OUT/BUILT-SHA256SUMS.txt"
h=$(cut -d' ' -f1 "$OUT/BUILT-SHA256SUMS.txt")
# a line per tested build (Homebrew's mksquashfs and the 4.6.1 that
# --build-tools makes pack the same files differently; both were tested)
if grep -q "^$h  iPod/Sailfish/sailfish.sqfs\$" "$HERE/IMAGE-SHA256SUMS.txt"; then echo "  iPod/Sailfish/sailfish.sqfs: the same file as the tested build"
else echo "  iPod/Sailfish/sailfish.sqfs: differs from the tested build (made from the same checked files; say so when you send results)"; fi
du -sh "$OUT/iPod/Sailfish"
echo "SFOS_REAL_IMAGE_OK: next, sh $KIT/copy-sfos-real.sh"
