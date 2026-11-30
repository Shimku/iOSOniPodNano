# Network and Agents on Linux for the iPod nano 7G

USB ethernet over the dock cable, a Bluetooth PAN client for a phone's
tether, and a small Agents tile that shows status from a laptop HTTP
server. Built on the Bluetooth headphones work (`cursor/linux-bt`) and
the later Linux tiles (`cursor/linux-android`).

This has not run on a real iPod. NanoEmu has no phone NAP and no
Mac-facing USB ethernet. The IP path and the Agents client were tested
on the build machine with a veth/TAP stand-in and qemu-arm, labelled
as such.

## What you get

- A **Network** tile: a USB network switch (CDC ECM over the dock
  cable) and a Bluetooth tether section (scan, then Internet on a
  phone's row).
- An **Agents** tile: polls a small HTTP/JSON server on your laptop,
  shows status, and can ask the laptop to stop a listed process only
  after you confirm on the iPod.
- The existing Settings tile is unchanged (USB serial console and
  Bluetooth headphones).

## How to get internet

1. **A phone (the wireless path).** Android (including the KEYone / KEY2
   Tethering & Mobile Hotspot menu, and stock Android on a Q25) or an
   iPhone Personal Hotspot can share internet over Bluetooth PAN. On
   the iPod: Network, turn Bluetooth on, Scan, tap Internet on the
   phone's row. The phone's tethering switch must already be on.
2. **The dock cable to a computer (the cabled path).** macOS 13 cannot
   share internet over Bluetooth PAN (Apple removed that in Monterey).
   Use USB network instead: Network, turn USB network on, plug the
   dock cable in. On the Mac, share internet to the new USB Ethernet
   interface, or set a static pair (iPod 192.168.7.2, Mac 192.168.7.1).
   This is also how the Agents tile reaches the laptop.

Pairings and leases stay in RAM and are gone when Linux ends. Nothing
is written to the iPod. The Bluetooth chip's patch file is still read
read-only from an iOS image already on the iPod, as before.

## Agents on the laptop

On the computer, create a token and a status file, then start the server
(it listens on one address; prefer the USB ethernet address):

```
openssl rand -hex 16 > ~/agents-token.txt
cat > ~/agents-status.json << EOF
[
  {"id": "build", "name": "overnight build", "status": "running",
   "pid": 1234, "can_stop": true, "note": "example"}
]
EOF
python3 agents-server.py --status ~/agents-status.json \\
    --token-file ~/agents-token.txt --bind 192.168.7.1 --port 8741
```

On the iPod (read-only copy into the `iOS` folder, after the usual
backup gate): `agents-token.txt` (the same token) and optionally
`agents.conf` with a line `url http://192.168.7.1:8741`. The server
never invents a token and never runs a shell; stop only sends SIGTERM
to a pid listed in the status file with `can_stop` true.

## Memory and browsers

Adding IPv4, BNEP and USB ECM costs some kernel memory; the measured
figures are in BTNET_PROGRESS.md after the new linux.bin is built.
HTTPS browsing is not in this kit: busybox wget is present but there
is no TLS helper in the RAM disk. A text browser (lynx/links) is
estimated at 2 to 4 MB plus TLS; netsurf-fb is estimated at 8 to 15 MB
and is tight at the Bluetooth-on memory level. Neither is shipped here
yet.
