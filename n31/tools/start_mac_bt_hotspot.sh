#!/bin/sh
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
echo "[N31-HOTSPOT] Starting zero-root PAN router (172.20.10.1/24, UDP :4556)..."
python3 "$ROOT/n31/tools/n31_pan_router.py" &
ROUTER_PID=$!
trap 'kill $ROUTER_PID 2>/dev/null || true' EXIT INT TERM
sleep 0.5
echo "[N31-HOTSPOT] Starting macOS Bluetooth PAN-NAP bridge (UUID 0x1116, BNEP PSM 0x000F)..."
"$ROOT/build/n31_mac_bt_hotspot"
