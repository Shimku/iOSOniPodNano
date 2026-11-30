#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the sfos-real-extra kit (no Jolla files in it).
#   sh make-sfos-real-extra.sh OUT_DIR BUILT_DIR IMAGE_SHA256 SFOS_EXTRA_DIR
# BUILT_DIR has usr/lib/nano-touchfix.so (touchfix.c built for VFPv3-D16) and
# usr/lib/libz.so.1.2.8, usr/lib/libpng15.so.15.21.0 (BUILD-open-libs.txt).
set -eu
OUT=$1; BUILT=$2; IMG=$3; SFX=$4
HERE=$(cd "$(dirname "$0")" && pwd); SR="$HERE/../sailfish-real"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp -a "$SR/rootfs/." "$T/"; cp -a "$BUILT/." "$T/"; chmod 755 "$T/init" "$T/usr/bin/invoker"
echo 56 > "$T/android.zram"
rm -rf "$OUT"; mkdir -p "$OUT/mac" "$OUT/src" "$OUT/LICENSES"
(cd "$T" && tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@1420070400 -cf - . | xz -9e > "$OUT/mac/sfreal-nano.tar.xz")
(cd "$OUT/mac" && sha256sum sfreal-nano.tar.xz > sfreal-nano.sha256)
cp "$SR/mksfreal.py" "$SR/rpms.lock" "$SR/make-sfos-real-image.sh" "$OUT/mac/"
echo "$IMG  iPod/Sailfish/sailfish.sqfs" > "$OUT/mac/IMAGE-SHA256SUMS.txt"
cp "$SR/touchfix.c" "$SR/BUILD-open-libs.txt" "$SR/rootfs/init" "$SR/rootfs/usr/bin/invoker" "$OUT/src/"
cp "$HERE/copy-sfos-real.sh" "$OUT/"; cp "$HERE/sfos-real-README.txt" "$OUT/README.txt"; cp "$HERE/sfos-real-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$SFX/SHA256SUMS.txt" "$OUT/sfos-SHA256SUMS.txt"
cp "$HERE/sfos-real-LICENSES/"* "$OUT/LICENSES/"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | sort | xargs sha256sum > SHA256SUMS.txt)
echo "made $OUT ($(du -sh "$OUT" | cut -f1))"
