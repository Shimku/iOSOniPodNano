#!/bin/sh
# Build and run the iPhone OS 1 rasterizer tests on this computer.
# Usage: run.sh [output folder for pictures]
# MBX_SRC=<other AppleMBXDevice.cpp> tests another copy (e.g. the old one).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="${MBX_SRC:-$here/../../../xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleMBXDevice.cpp}"
tmp=$(mktemp -d)
python3 "$here/extract.py" "$src" "$tmp/raster_extract.inc"
${CXX:-c++} -std=c++11 -O1 -w -I"$here" -I"$tmp" "$here/tests.cpp" -o "$tmp/tests"
[ -n "$1" ] && mkdir -p "$1"
rc=0; "$tmp/tests" ${1:+"$1"} || rc=$?
rm -rf "$tmp"
exit $rc
