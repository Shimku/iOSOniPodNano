#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the llm110-extra folder: the 110M Chat model streamed from flash.
# Usage: make-llm110-extra.sh EXTRAS_ALL LINUX_BIN MODELS OUT
# EXTRAS_ALL is extras-all (checked against its SHA256SUMS.txt; its
# licences come along), LINUX_BIN the linux-nano7.bin built from this
# branch, MODELS the folder with tllm110M.bin (mkmodel.py --seq 256 of
# tinyllamas stories110M.bin).
set -eu
EA=$(cd "$1" && pwd)
BIN=$2
M=$3
OUT=$4
HERE=$(cd "$(dirname "$0")" && pwd)
(cd "$EA" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "extras-all is damaged"; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/Data/TinyLLM" "$OUT/LICENSES/sources"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
python3 "$HERE/../tools/q4all.py" "$M/tllm110M.bin" "$OUT/iPod/Apps/Data/TinyLLM/tllm110M-q4.bin" >/dev/null
cp -R "$EA/LICENSES/." "$OUT/LICENSES/"
cp "$EA/SOURCES.txt" "$OUT/LICENSES/sources/extras-all-SOURCES.txt"
cp "$HERE/llm110-LICENSE-models.txt" "$OUT/LICENSES/LICENSE-models.txt"
cp "$HERE/llm110-README.txt" "$OUT/README.txt"
cp "$HERE/llm110-SOURCES.txt" "$OUT/SOURCES.txt"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256sum "$f"; done > SHA256SUMS.txt)
echo "made $OUT: $(find "$OUT" -type f | wc -l) files, iPod part $(du -sb "$OUT/iPod" | cut -f1) bytes"
