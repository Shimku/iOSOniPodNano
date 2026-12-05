#!/bin/sh
# nano-shot.sh: on the Mac, save what is on the iPod's screen as a PNG,
# over the normal dock cable, from Linux on the iPod nano 7G (any tile:
# Android, Sailfish, Chat, Linux). The iPod needs the USB serial console
# on (an empty file iOS/usblog on it, as for nano-usb-log.sh) and the cable
# plugged in after the tile has started.
#
#   sh nano-shot.sh              one screenshot
#   sh nano-shot.sh --sideways   turned for Chat and the Linux tile, which
#                                are drawn sideways on the panel
#   sh nano-shot.sh PORT ...     that port (/dev/cu.usbmodem...)
#
# Saved to ~/nano7-tests/shots/ipod-<date>.png. It sends the iPod the word
# "shot"; the iPod sends its screen back as text (initramfs/nano-shot) and
# then its log again from the start. Stop nano-usb-log.sh first (one
# program at a time on the port). Nothing is written to the iPod. Needs
# only the Mac's own python3.
set -u
port=; turn=0
for a in "$@"; do
    case "$a" in
    --sideways) turn=1 ;;
    /dev/*) port=$a ;;
    *) sed -n '9,12p' "$0"; exit 2 ;;
    esac
done
if [ -z "$port" ]; then
    n=0
    for p in /dev/cu.usbmodem*; do
        [ -e "$p" ] || continue
        n=$((n + 1)); port=$p
    done
    [ "$n" = 1 ] || { echo "No iPod port (or more than one): plug the iPod in after starting a tile, with iOS/usblog on it. Ports:"; ls /dev/cu.usbmodem* 2>/dev/null; exit 1; }
fi
dir="$HOME/nano7-tests/shots"
mkdir -p "$dir" || exit 1
out="$dir/ipod-$(date +%Y%m%d-%H%M%S).png"
exec 3<>"$port" || exit 1
stty raw -echo <&3 || exit 1
# fd 3 keeps the port open with these settings while python reads it
python3 - "$port" "$out" "$turn" <<'EOF' || exit 1
import base64, struct, sys, time, zlib, os, select

port, out, turn = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
os.write(fd, b"\rshot\r")
buf, head, data, end = b"", None, [], time.time() + 60
while time.time() < end:
    r, _, _ = select.select([fd], [], [], 1)
    if not r:
        continue
    chunk = os.read(fd, 65536)
    if not chunk:
        break
    buf += chunk
    while b"\n" in buf:
        line, buf = buf.split(b"\n", 1)
        line = line.strip(b"\r ")
        if head is None:
            if line.startswith(b"NANO7SHOT BEGIN "):
                head = [int(x) for x in line.split()[2:6]]
        elif line == b"NANO7SHOT END":
            end = 0
            break
        else:
            data.append(line)
if head is None or end != 0:
    sys.exit("no screenshot came back in 60 s (is iOS/usblog on the iPod, and the cable in after the tile started?)")
w, h, bpp, stride = head
raw = base64.b64decode(b"".join(data))
if len(raw) < stride * h:
    sys.exit("the screenshot was cut short: %d of %d bytes" % (len(raw), stride * h))
rows = []
for y in range(h):
    line = raw[y * stride:y * stride + w * bpp // 8]
    px = []
    if bpp == 16:                         # RGB565, little-endian
        for i in range(0, len(line), 2):
            v = line[i] | line[i + 1] << 8
            px.append(((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
    elif bpp == 32:                       # a8r8g8b8: bytes B, G, R, A
        for i in range(0, len(line), 4):
            px.append((line[i + 2], line[i + 1], line[i]))
    else:
        sys.exit("%d bits per pixel: not known here" % bpp)
    rows.append(px)
if turn:                                  # drawn sideways: turn a quarter to the left
    rows = [[rows[y][x] for y in range(h)] for x in range(w - 1, -1, -1)]
    w, h = h, w
png = b"\x89PNG\r\n\x1a\n"
def chunk(t, b):
    return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(b"".join(b"\0" + bytes(c for p in r for c in p) for r in rows), 9))
png += chunk(b"IEND", b"")
open(out, "wb").write(png)
print("Saved: %s (%d x %d)" % (out, w, h))
EOF
