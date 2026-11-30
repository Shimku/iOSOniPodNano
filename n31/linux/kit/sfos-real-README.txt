Sailfish OS 1.1.6.27 on the iPod: the real Jolla home screen (sfos-real-extra)
==============================================================================

Only use this on your own iPod. Never on your friend's iPod.

This replaces the Nemo image of sfos-extra's Sailfish tile with a real,
older Sailfish OS: Jolla's own Sailfish OS 1.1.6.27 (2015) programs,
running on the nano under Linux. You see Jolla's home screen (lipstick
with the Jolla home, Silica look), its switcher with the clock and
status icons, its app launcher, and Jolla Settings opens from it.

It is slow and it is tight on memory. It was tested in NanoEmu (the
emulator) only; nothing has run on a real iPod yet. Every figure below
is from the emulator (measured there), not from an iPod.

WHY 1.1.6.27
- The nano's CPU (Cortex-A5 class, VFPv3-D16) has no NEON. Jolla built
  Sailfish OS 1.1.7 and later for NEON, and those stop at the first
  program with "illegal instruction" (measured).
- Sailfish OS 1.1.6.27 and older were built without NEON (Jolla's own
  build settings say -mfpu=vfpv3-d16; the binaries' build tags agree).
  Only a few open libraries were built with NEON in it: zlib and libpng
  are rebuilt here without NEON from Jolla's source packages
  (src/BUILD-open-libs.txt). The others (pulseaudio, libav and other
  media parts) are not used by the home screen or Settings.

JOLLA'S SOFTWARE IS NOT IN THIS KIT
Many of the packages are Jolla's closed software (Silica, the Jolla home
screen, Jolla Settings, Contacts, Gallery). They are not in this folder
and must not be shared. mac/make-sfos-real-image.sh downloads them on
your Mac from Jolla's public repository (releases.jolla.com) at build
time, checks each one against the SHA-256 in mac/rpms.lock, and makes
the image on your Mac, for your own iPod. This folder only has our own
scripts and small parts (sfreal-nano.tar.xz, source in src/) and the
open zlib/libpng rebuilt without NEON.

EMULATOR RESULTS (measured in NanoEmu, 56 MB compressed swap in RAM)
- Jolla home on screen about 30 s after you tap Start.
- Free memory (MemAvailable) with the home screen:
    Bluetooth off: about 28 MB (swap used 22 to 24 MB of 56)
    Bluetooth on:  27 MB at first, 20 MB after 5 minutes
  lipstick (the home screen) alone uses about 22 MB of RAM plus 22 to
  25 MB of swap.
- Settings opens from the launcher: you see Jolla's switcher with a
  Settings card and a progress ring, then (Bluetooth off) Settings' main
  page about 40 to 60 s after the tap. With Settings open:
    Bluetooth off: MemAvailable 20 to 21 MB, swap left 6 to 7 MB
    Bluetooth on:  MemAvailable 17 MB, swap left 5 MB
- No "illegal instruction" crash and no out-of-memory kill seen.
- The image is made the same way every time (same check number twice).

KNOWN PROBLEMS
- Settings gets stuck on its cover: after about a minute it shows the
  Settings icon on white instead of its page, and taps do not bring the
  page back. Cause not found. With Bluetooth on the page was not seen at
  all, only the cover.
- Settings' labels are untranslated ("!!applications",
  "!!system_settings"); only its Accounts part is installed.
- No Jolla wallpaper: Jolla's ambience packages are not in this
  release's repository, so the kit uses its own plain blue wallpaper.
- Very slow: the system swaps a lot; expect waits of a minute.
- Memory is the limit: with Settings open only about 5 to 7 MB of swap
  is left. Opening a second app will probably run out (estimated, not
  tried).
- Contacts and Gallery are in the image but were not tested.
- Icons are the 540-pixel phone size (no smaller set in the theme).
- No phone, network, sound or notifications. The clock starts at
  1 January 1970 (Linux on the iPod does not know the time).
- Home, Volume and Power: no visible effect seen on the home screen in
  the emulator. Power does not turn the screen off (on purpose: Jolla's
  mce has no backlight to drive on the nano, so the screen stays on).
- Nothing has run on a real iPod yet.

WHAT IS IN THIS FOLDER
- copy-sfos-real.sh: puts the image on the iPod in place of sfos-extra's
  Nemo image (keeps a copy of that one on the Mac), and --undo puts the
  Nemo image back. Needs sfos-extra on the iPod first.
- mac/make-sfos-real-image.sh: makes the image on this Mac (mksfreal.py
  does the work; downloads 348 Jolla packages, about 113 MB, the first
  time; the image is about 171 MB).
- mac/rpms.lock: the packages, their Jolla URLs and SHA-256.
- mac/sfreal-nano.tar.xz (0.1 MB): start script, touch fix, app starter,
  wallpaper, D-Bus rule, rebuilt zlib/libpng. Sources in src/.
- mac/IMAGE-SHA256SUMS.txt: the image made on Linux for the emulator
  tests; the script says whether yours is the same file.
- sfos-SHA256SUMS.txt: sfos-extra's check numbers (its linux.bin).
- LICENSES/, SOURCES.txt, SHA256SUMS.txt.

TO LEAVE SAILFISH
Hold Home for 2 seconds: the iPod restarts into the iPod software (the
same as in sfos-extra; Linux does it). Nothing is saved: Sailfish runs
from a read-only image and everything it writes stays in memory.

STEP 0: THE MAC'S TOOLS (Mac, iPod unplugged, once)
    source ~/nano7/env.sh
    cd /path/to/sfos-real-extra
    shasum -a 256 -c SHA256SUMS.txt
    sh mac/make-sfos-real-image.sh --tools
If it says mksquashfs is missing: sh mac/make-sfos-real-image.sh --build-tools
(or use the one sfos-extra built: it looks in ../sfos-extra/tools/bin).

STEP 1: MAKE THE IMAGE (Mac, internet; estimated 5 to 15 minutes, mostly the 113 MB download)
    sh mac/make-sfos-real-image.sh
It ends with SFOS_REAL_IMAGE_OK.

STEP 2: COPY (iPod in Disk Mode, after a fresh backup)
sfos-extra must already be on the iPod (its copy-sfos.sh). Then:
    cd ~/nano7/nano7kit && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd /path/to/sfos-real-extra
    sh copy-sfos-real.sh --check
    sh copy-sfos-real.sh
It ends with SFOS_REAL_COPY_OK. Eject the iPod in Finder.

STEP 3: TRY IT
Boot Linux on the iPod as for sfos-extra, tap the Sailfish tile, Start.
Wait about a minute (a spinner first). The bottom row shows Contacts, Gallery
and Settings; swipe up for the rest of the launcher. Tap
Settings and wait about a minute.

PUTTING IT BACK
    sh copy-sfos-real.sh --undo      (sfos-extra's Nemo image back)
Then, if you want Sailfish off entirely, sfos-extra's copy-sfos.sh --undo.
