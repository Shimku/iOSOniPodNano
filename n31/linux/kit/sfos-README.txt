Sailfish from the iPod: the Sailfish tile (Nemo, open parts only)
================================================================

Only use this on your own iPod. Never on your friend's iPod.

This adds a "Sailfish" tile to the Linux home screen. It starts a small
phone-style system built from the open parts of Sailfish OS: lipstick
(Sailfish OS's compositor, in Nemo Mobile's Qt 5.15 version), Sailfish
OS's open libraries (mce, dsme, keepalive, resource and D-Bus parts),
and a simple home screen made for the nano's screen, with four apps:
About, Calculator, Clocks and Same Game.

WHY NOT SAILFISH OS ITSELF
- Jolla's Sailfish OS packages for 32-bit ARM are built for NEON, which
  the nano's CPU does not have: they stop at the first program
  (the dynamic loader dies with "illegal instruction").
- Sailfish's look (Silica), its home screen and its apps are closed
  source, so they cannot be rebuilt for the nano or put in this kit.
So this is the open base underneath Sailfish OS, rebuilt without NEON on
Debian's armhf packages. It looks plainer than Sailfish OS.

Sailfish runs from a read-only image file in the iPod's Sailfish
folder; everything it writes stays in memory and is gone when it ends.
Nothing has run on a real iPod yet: it was tested in NanoEmu (the
emulator) only, so every time and memory figure below is from the
emulator.

EMULATOR RESULTS (measured)
- Home screen about 16 to 21 s after you tap Start.
- Memory free with the home screen up: about 42 MB with Bluetooth off,
  about 38 MB with Bluetooth on; about 30 to 38 MB with an app open.
- Each app opened within about 20 s (the test's timing, which includes
  its own waits). Calculator is shrunk to fit and is
  still cut a little on the right.
- No sound in this version (pressing Volume shows "No sound").
- The clock shows 1 January 1970 (Linux on the iPod does not know the
  time yet).

WHAT IS IN THIS FOLDER
- copy-sfos.sh: puts the files on the iPod (plain file copies, nothing
  else), keeps a copy on the Mac of anything it replaces, and takes
  everything off again (--undo).
- iPod/iOS/linux.bin (6.2 MB): the Android kit's Linux (everything from
  extras-all, the GBA tile, the Android tile) plus the Sailfish tile. It
  replaces the iPod's linux.bin while you test. The Android tile still
  works with it.
- mac/make-sailfish-image.sh: makes the Sailfish image on this Mac
  (mksfos.py does the work). It downloads Debian's own armhf packages
  listed in mac/debs.lock (each checked by its SHA-256) and adds
  mac/nemo-nano.tar.xz (the parts built from source, 1 MB).
- mac/IMAGE-SHA256SUMS.txt: the check number of the image made on Linux
  for the emulator tests; the script says whether yours is the same.
- sunday-SHA256SUMS.txt, extras-SHA256SUMS.txt, android-SHA256SUMS.txt:
  the other kits' check numbers (the script checks the iPod with them).
- LICENSES/: the licence texts; SOURCES.txt: where the source code is.
- SHA256SUMS.txt: check numbers; the script checks them by itself.

THE IPOD'S BUTTONS IN SAILFISH
- Home: back to the home screen (from an app, or from the app page).
- Power: closes the app in front.
- Play/Pause: passed to the app.
- Volume + and -: shows "No sound" (the headphone level stays where
  Linux put it).
- The touch screen: tap to open an app; swipe up for the app page,
  down for the first page.
- To leave Sailfish: hold Home for 2 seconds. The iPod restarts into
  the iPod software (nothing was written, so nothing is lost or
  changed).

STEP 0: THE MAC'S TOOLS (Mac, iPod unplugged, once)
Open Terminal. Type "cd " (with a space), drag this sfos-extra folder
into the Terminal window and press Enter, so that the first two lines
are exactly (with your folder's path):

    source ~/nano7/env.sh
    cd /path/to/sfos-extra

Check the folder first (every line should end in OK; if one does not,
stop and copy the folder from the Linux box again):

    shasum -a 256 -c SHA256SUMS.txt

Then:

    sh mac/make-sailfish-image.sh --tools

If the last line is SAILFISH_TOOLS_OK, go to step 1. It also finds the
mksquashfs that the Android kit built (android-extra/tools/bin, if that
folder sits next to this one). Otherwise:

    xcode-select --install
    sh mac/make-sailfish-image.sh --build-tools

This downloads the release sources of lz4 1.10.0 and squashfs-tools
4.6.1 (each checked by its SHA-256), builds mksquashfs inside this
folder (tools/bin) and ends with SAILFISH_TOOLS_OK. Nothing is installed
anywhere else.

STEP 1: MAKE THE SAILFISH IMAGE (Mac, iPod unplugged, same Terminal
window, still in the sfos-extra folder)

    sh mac/make-sailfish-image.sh

It downloads about 56 MB from deb.debian.org (into dl/, kept for next
time), checks each package's SHA-256, and writes
images/iPod/Sailfish/sailfish.sqfs (about 74 MB). It needs about 400 MB
of free space while it runs (an estimate). The last line should be
SAILFISH_IMAGE_OK. It says whether the image is the same file as the
one tested in the emulator (if it differs, it was still made from the
same checked packages; say so when you send results).

STEP 2: BACKUP (stop here if it fails)
Put the iPod in Disk Mode and wait until Finder shows it. In Terminal:

    source ~/nano7/env.sh
    cd ~/nano7/nano7kit
    ./start nabase status
    ./start nabase backup

Continue only if the last line is NABASE_BACKUP_OK.

STEP 3: THE ONE COPY (in the same Terminal window, straight after step 2)
If you want the Android kit too, copy it first (its README), then this.
Type "sh " (with a space), drag copy-sfos.sh from this folder into the
Terminal window, press Enter:

    sh /path/to/sfos-extra/copy-sfos.sh

It refuses to start unless step 2 finished in the last 2 hours, uses the
iPod that the backup found, and only goes on if the Sunday kit and the
extras (or the Android kit's linux.bin) are on that iPod exactly as
copied from this Mac. The GBA tile (Part 6) and the 110M (Part 5) must
be off. It checks there is room (the image plus 10 MB to spare), keeps
the iPod's linux.bin in ~/nano7-tests/ipod-originals/sfos-extra/,
copies linux.bin and the image (into a new Sailfish folder on the iPod),
and reads back every file. The last line should be SAILFISH_COPY_OK.
Eject the iPod in Finder. If it says STOPPED, nothing more was changed:
send the Terminal text. Running it again is safe.

To look without changing anything (iPod in Disk Mode, within 2 hours of
a backup):

    sh /path/to/sfos-extra/copy-sfos.sh --check

STEP 4: THE TESTS
SUNDAY_RUNBOOK.md, "Part 8: Sailfish" (S1 to S5).

STEP 5: TAKE IT OFF (when you are done; before the Android kit's --undo
and before copy-extras.sh --undo)
Backup gate (step 2), then:

    sh /path/to/sfos-extra/copy-sfos.sh --undo

The last line should be SAILFISH_UNDO_OK: the linux.bin from before is
back (the extras' or the Android kit's), the image and the Sailfish
folder are gone, and every file it checks matches again.

If the iPod freezes: hold Home and Power together until it restarts
(nothing on it was changed).
