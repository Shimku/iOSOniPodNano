# Bluetooth headphones (optional, untested on a real iPod)

Music, Doom and the other Linux programs, and Rockbox, can play to
Bluetooth headphones (A2DP). Off at every start; nothing touches the chip
until it is switched on (Settings tile, or `bt on`).

## Parts

- Kernel: `kernel/arch/arm/mach-nano7/nano7-bt.c` (UART1 with the Broadcom
  BCM2076B1 behind it, the chip's power and reset through the PMU, sending
  by DMA; the header comment says where each step comes from), offered to
  mainline `hci_uart` + `hci_bcm` + `btbcm` through the device tree's
  `bluetooth` node (`nano7.dts`). `kernel/0003-bluetooth-btbcm-features-optional.patch`
  lets set-up go on when the chip does not answer the Broadcom
  "controller features" query (NanoEmu's chip model does not; unknown
  whether the real chip does). Kernel options: `kernel/nano7.config`
  (Bluetooth BR/EDR only, no LE; loop devices and HFS+ for the patch file).
- Chip patch: read at `bt on`, read-only, from an iOS image in the iPod's
  `iOS` folder (`usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd`
  inside it, the file iOS's BlueTool loads); the image is mounted
  read-only through a loop device, the kernel reads the patch through a
  link in RAM, and the image is let go once the chip is set up. Without
  one, the chip runs its ROM code. Nothing is copied or written.
- Programs (`build-userland.sh`, downloads in `sources.txt`, checked by
  SHA-256): D-Bus 1.14.10, BlueZ 5.79 (`bluetoothd`), bluez-alsa 4.3.1
  (`bluealsa`, `bluealsa-cli`) with GLib, SBC, alsa-lib, expat, libffi,
  PCRE2, zlib; all static (musl). Ours: `btpcm.c` (the sound: volume and
  ear-safety ceiling, below), `btaddr.c` (gives the chip the address iOS
  uses if it still has Broadcom's default), `btscan.c` (a scan that keeps
  its D-Bus connection). btstack is not used (its licence does not allow
  this use). The programs, 7.6 MB, are one 1.6 MB xz file in the RAM disk
  (`bt.tar.xz`); `bt on` unpacks it into `/tmp/bt/bin` and `bt off`
  deletes that, so with Bluetooth off they cost 1.6 MB (Chat's 42M model
  needs the rest).
- `bt` (shell): `on`, `off`, `status`, `scan [S]`, `devices`, `pair ADDR`,
  `connect ADDR`, `disconnect [ADDR]`. Pairing keys are in
  `/var/lib/bluetooth`, in RAM: gone when Linux ends.
- Settings tile (`initramfs/settings.c`): a Bluetooth card under the USB
  one: switch, Scan, a row per device (name and address; tap to pair and
  connect, tap again to disconnect).
- Sound route: while headphones are connected, `bt` starts
  `btpcm | bluealsa-cli open ...` and `/tmp/bt/route` exists;
  `sound/nanosnd.h` then sends programs' sound to the FIFO `/tmp/bt/pcm`
  (48 kHz is resampled to 44.1 kHz) instead of the wired card, and goes
  back to the wired card when the route goes away. `btpcm` applies the
  iPod's volume (the codec level and the headphone mute switch) in
  software and never lets the level above -20 dB, as for the wired output.
- Rockbox (`rockbox/init`): if the iPod has `iOS/rockbox-bluetooth.txt`
  with an address on its first line, the headphones are paired and
  connected before Rockbox starts and Rockbox plays there (its read-only
  guard allows only the FIFO); otherwise wired, as before.

## Test

`make bt-test` (about 5 minutes; `tests/bt_emu.py`), NanoEmu with its
BCM2076B1 model and its pretend headphones (`bt-peer=headset`, which
decode the SBC stream into a file): off at start; Settings switch, Scan
finds the headphones, a tap pairs and connects; pairing keys in RAM and
the iPod's files still read-only; test tones reach the headphones at the
wired volume and never above -20 dB at full volume; after a disconnect
the sound is wired again; off holds the chip in reset, stops the programs
and deletes them; with a made-up patch file in a test iOS image the patch
is sent and launched and the image let go; Rockbox plays an MP3 to the
headphones and not to the wired output; the flash file never changes.
Screenshots in `$(OUT)/bt-test/shots`. It needs `mkfs.hfsplus` (hfsprogs)
for the patch part.

## Not tested on a real iPod

Everything. In particular: the chip's power-up and reset under Linux, the
UART speed (its clock source is not modelled in NanoEmu), the DMA sending
on hardware, whether the real chip answers the queries Linux sends at
set-up, the real patch file being accepted, the radio, real headphones
(pairing, PIN, SBC settings), and whether 10 ms polling keeps the sound
smooth.
