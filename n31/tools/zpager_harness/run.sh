#!/bin/sh
# Build and run the page compressor tests on this computer (with memory checks).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="${ZP_SRC:-$here/../../../xnu/osfmk/vm/n31_zpager.c}"
tmp=$(mktemp -d)
python3 "$here/extract.py" "$src" "$tmp/lz4_extract.inc"
${CC:-cc} -O1 -w -fsanitize=address,undefined -fno-sanitize-recover=all -I"$tmp" "$here/tests.c" -o "$tmp/tests"
rc=0; "$tmp/tests" || rc=$?
rm -rf "$tmp"
exit $rc
