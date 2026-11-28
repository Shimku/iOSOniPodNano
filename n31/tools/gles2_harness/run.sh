#!/bin/sh
# Build the GLES2 shim harness for this host and render every demo.
#   ./run.sh [OUTDIR]     (default: ./out; PNGs too if ImageMagick is present)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
${CC:-cc} -O1 -w -o "$out/harness" "$here/harness.c" -lm -ldl
"$out/harness" "$out"
if command -v convert >/dev/null 2>&1; then
    for f in "$out"/*.ppm; do convert "$f" "${f%.ppm}.png"; done
fi
