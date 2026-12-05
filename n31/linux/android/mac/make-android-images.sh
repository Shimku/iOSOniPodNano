#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the Android images for the Android tile on this Mac, from Google's
# own Android SDK system images. Nothing from Google comes with this
# folder: each zip is downloaded from dl.google.com/android/repository/
# and checked against the sha1 Google lists for it (mkandroid.py, RELS),
# then turned into one read-only squashfs file per release.
#
#   sh mac/make-android-images.sh            1.6 2.2 2.3 4.0 (about 245 MB on the iPod)
#   sh mac/make-android-images.sh 2.3        only 2.3.7 (61 MB)
#   sh mac/make-android-images.sh 4.2        4.2.2 too (an experiment; about 120 MB to download)
#   sh mac/make-android-images.sh --tools    only check the tools
#   sh mac/make-android-images.sh --build-tools
#                                 make mksquashfs and debugfs here, from their
#                                 release sources (for a Mac where Homebrew
#                                 has no ready-made copies, like macOS 13 on
#                                 Intel), into tools/bin in this folder
#
# Needs mksquashfs 4.6 or later with lz4, and debugfs: from Homebrew
# (brew install squashfs e2fsprogs) or from --build-tools (needs the Xcode
# command line tools: xcode-select --install). Plus the Mac's own python3
# (3.9 or later) and curl.
# Apps: six open-source apps from F-Droid's archive (checked by SHA-256)
# are downloaded too: Frozen Bubble, Replica Island and OpenSudoku into
# images/iPod/Android/apps/ (the copy step puts them in the iPod's
# Android/apps folder), Notepad, Arity and Blockinger into more-apps/ here. On the iPod, Android/apps is yours: drag any .apk into it
# in Finder (Disk Mode) to add an app, delete one to remove it.
# Writes only inside this folder: downloads in dl/, the images in
# images/iPod/Android/, their check numbers in images/BUILT-SHA256SUMS.txt,
# and with --build-tools the sources in tools/src and the programs in
# tools/bin.
# The iPod is not touched (copy-android.sh does the copy).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
OUT="$KIT/images"
DL="$KIT/dl"
# an earlier android-images kit next to this one may have built them (--build-tools)
for d in "$KIT/tools/bin" "$KIT"/../android-images-*/tools/bin /usr/local/bin /opt/homebrew/bin /usr/local/opt/e2fsprogs/sbin /opt/homebrew/opt/e2fsprogs/sbin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
# tools/bin (--build-tools) comes first
PATH="$KIT/tools/bin:$PATH"
export PATH
die() { echo "STOPPED: $*"; exit 1; }

# --build-tools: release sources, each checked by its SHA-256 (lz4's from
# its release page, squashfs-tools' the same as Homebrew's 4.6.1 formula,
# e2fsprogs' from kernel.org's signed sha256sums.asc)
LZ4_URL=https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz
LZ4_SHA=537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b
SQ_URL=https://github.com/plougher/squashfs-tools/releases/download/4.6.1/squashfs-tools-4.6.1.tar.gz
SQ_SHA=94201754b36121a9f022a190c75f718441df15402df32c2b520ca331a107511c
E2_URL=https://mirrors.edge.kernel.org/pub/linux/kernel/people/tytso/e2fsprogs/v1.47.1/e2fsprogs-1.47.1.tar.xz
E2_SHA=5a33dc047fd47284bca4bb10c13cfe7896377ae3d01cb81a05d406025d99e0d1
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
	get_src "$LZ4_URL" "$LZ4_SHA"; get_src "$SQ_URL" "$SQ_SHA"; get_src "$E2_URL" "$E2_SHA"
	L="$S/lz4-1.10.0/lib"
	echo "== lz4 (static library)"
	make -C "$L" liblz4.a > "$S/lz4.log" 2>&1 || die "lz4 build failed: $S/lz4.log"
	echo "== mksquashfs 4.6.1 (gzip and lz4)"
	make -C "$S/squashfs-tools-4.6.1/squashfs-tools" mksquashfs GZIP_SUPPORT=1 LZ4_SUPPORT=1 XZ_SUPPORT=0 \
		LZO_SUPPORT=0 LZMA_XZ_SUPPORT=0 ZSTD_SUPPORT=0 EXTRA_CFLAGS="-std=gnu99 -I$L" EXTRA_LDFLAGS="-L$L" \
		> "$S/squashfs.log" 2>&1 || die "mksquashfs build failed: $S/squashfs.log"
	cp "$S/squashfs-tools-4.6.1/squashfs-tools/mksquashfs" "$KIT/tools/bin/" || die "copy failed"
	echo "== debugfs 1.47.1 (a few minutes)"
	(cd "$S/e2fsprogs-1.47.1" && ./configure --disable-nls --disable-fuse2fs --disable-e2initrd-helper \
		--disable-elf-shlibs --disable-bsd-shlibs "MKDIR_P=mkdir -p" && make libs && make -C debugfs debugfs) \
		> "$S/e2fsprogs.log" 2>&1 || die "debugfs build failed: $S/e2fsprogs.log"
	cp "$S/e2fsprogs-1.47.1/debugfs/debugfs" "$KIT/tools/bin/" || die "copy failed"
	echo "made $KIT/tools/bin/mksquashfs and debugfs"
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
	echo "missing: mksquashfs (brew install squashfs)"; ok=0
fi
command -v debugfs >/dev/null || { echo "missing: debugfs (brew install e2fsprogs)"; ok=0; }
python3 -c 'import sys; sys.exit(sys.version_info < (3, 9))' || { echo "python3 3.9 or later needed"; ok=0; }
[ $ok = 1 ] || die "install what is missing, then run this again (a Mac without Homebrew: sh mac/make-android-images.sh --build-tools)"
echo "tools: python3 $(python3 -c 'import platform; print(platform.python_version())'), $(mksquashfs -version | head -n 1), $(debugfs -V 2>&1 | head -n 1)"
[ "${1:-}" = --tools ] && { echo "ANDROID_TOOLS_OK"; exit 0; }

RELS=${*:-1.6 2.2 2.3 4.0}
mkdir -p "$OUT/iPod/Android" "$DL" || die "cannot make $OUT"
# Google's zips from an earlier kit folder, so they are not downloaded
# again. mkandroid.py looks for them in dl/android-sdk/ (this script used to
# put them in dl/, where they were not used: everything was downloaded
# again; found on Nikita's Mac, 3 Dec). Where they may be: ANDROID_DL_FROM
# (the folder, or its android-sdk/), else anywhere up to 7 levels down in
# ~/nano7-tests, ~/Downloads, ~/Desktop (the first Android kit kept them in
# android-extra/dl/android-sdk/). A copy is used only if its sha1 is the one
# mkandroid.py has for it; mkandroid.py checks again.
SDK="$DL/android-sdk"
mkdir -p "$SDK" || die "cannot make $SDK"
sha1_of() { shasum -a 1 "$1" | cut -d' ' -f1; }
want_sha1() { sed -n "s/.*\"$1\", \"\([0-9a-f]\{40\}\)\".*/\1/p" "$HERE/mkandroid.py" | head -n 1; }
zip_of() { sed -n "s/^    \"$1\": ([A-Z] + \"\([^\"]*\)\".*/\1/p" "$HERE/mkandroid.py"; }
CAND="$DL/.candidates"
for r in $RELS; do
	z=$(zip_of "$r"); [ -n "$z" ] || continue
	[ -f "$SDK/$z" ] && continue
	[ -f "$DL/$z" ] && mv "$DL/$z" "$SDK/$z" && continue	# left in dl/ by the earlier script
	w=$(want_sha1 "$z")
	# candidates, one path a line (folder names may have spaces)
	{
		if [ -n "${ANDROID_DL_FROM:-}" ]; then
			echo "$ANDROID_DL_FROM/$z"; echo "$ANDROID_DL_FROM/android-sdk/$z"
		fi
		if [ -n "${ANDROID_DL_SEARCH:-}" ]; then echo "$ANDROID_DL_SEARCH"
		else printf '%s\n' "$HOME/nano7-tests" "$HOME/Downloads" "$HOME/Desktop"; fi |
		while IFS= read -r root; do
			[ -d "$root" ] && find "$root" -maxdepth 7 -type f -name "$z" 2>/dev/null
		done
	} > "$CAND"
	while IFS= read -r f; do
		case "$f" in "$KIT"/*) continue ;; esac
		[ -f "$f" ] || continue
		if [ "$(sha1_of "$f")" = "$w" ]; then
			cp "$f" "$SDK/$z.part" && mv "$SDK/$z.part" "$SDK/$z" && echo "  reusing $z from $(dirname "$f")" && break
		else
			echo "  not using $f: its sha1 is not Google's"
		fi
	done < "$CAND"
done
rm -f "$CAND"
for r in $RELS; do
	case "$r" in 1.6|2.2|2.3|4.0|4.2|4.4) ;; *) die "release $r: one of 1.6 2.2 2.3 4.0 4.2 (4.4 also builds, it is very slow)";; esac
	echo "== Android $r"
	python3 "$HERE/mkandroid.py" "$r" "$OUT/work" --dl "$DL" || die "making the $r image failed (the text above says why)"
	mv -f "$OUT/work/android-$r.sqfs" "$OUT/iPod/Android/android-$r.sqfs" || die "move failed"
	mv -f "$OUT/work/android-$r.txt" "$OUT/android-$r-changes.txt"
done
rmdir "$OUT/work" 2>/dev/null
echo "== apps from F-Droid"
python3 "$HERE/mkandroid.py" --get-apps "$OUT/iPod/Android/apps" "$KIT/more-apps" --dl "$DL" || die "downloading the apps failed (the text above says why)"
# check numbers of what is there now, and how they compare with the build
# these instructions were tested with (IMAGES-SHA256SUMS.txt, made on Linux)
(cd "$OUT" && for f in iPod/Android/android-*.sqfs iPod/Android/apps/*.apk; do
	[ -f "$f" ] && shasum -a 256 "$f"
done) > "$OUT/BUILT-SHA256SUMS.txt"
# (a line per tested build: Homebrew's mksquashfs and --build-tools' 4.6.1
# write the same files differently, and both were tested)
while read -r h f; do
	if grep -q "^$h  $f\$" "$HERE/IMAGES-SHA256SUMS.txt"; then echo "  $f: the same file as the tested build"
	else echo "  $f: differs from the tested build (made from the same checked Google file; say so when you send results)"; fi
done < "$OUT/BUILT-SHA256SUMS.txt"
du -sh "$OUT/iPod/Android"
next=copy-android.sh; [ -f "$KIT/copy-android-images.sh" ] && next=copy-android-images.sh
echo "ANDROID_IMAGES_OK: next, sh $KIT/$next"
