The optional extras: everything in one folder and one copy step
================================================================

Only use this on your own iPod. Never on your friend's iPod.

This puts the five optional extras on the iPod at once, on top of the
Sunday kit: USB serial console, Rockbox, Bluetooth headphones, Quake and
ScummVM. It replaces the separate folders usb-serial-extra, rockbox-extra,
bt-extra, quake-extra and scummvm-extra (don't mix files from them). The
sunday-all kit is unchanged and must already be on the iPod. Nothing here
has run on a real iPod yet; it was tested in NanoEmu only.

WHAT IS IN THIS FOLDER
- copy-extras.sh: puts the files below on the iPod (plain file copies,
  nothing else), keeps a copy on the Mac of anything it replaces, and can
  take everything off again (--undo), back to the Sunday kit exactly.
- iPod/: the files, in the same folders as they go on the iPod (about
  130 MB; Finder counts the same as 136 MB):
  - iOS/linux.bin (5.7 MB): Linux with everything: the home screen with
    nine tiles (Shell, Story, Doom; Music, Paint, Chat; Quake, ScummVM,
    Settings), the USB serial console and Bluetooth in Settings. It
    replaces the kit's linux.bin.
  - iOS/rockbox.bin (5.7 MB): the Rockbox music player (with the
    Bluetooth option).
  - Apps/iOS.nanoapp: the kit's iOS app plus a "Rockbox" row. It replaces
    the kit's app (your settings in that folder are left alone).
  - Apps/Data/Quake/LibreQuake: LibreQuake, a free game for Quake (50 MB).
  - Apps/Data/ScummVM: four freeware adventures from scummvm.org (Beneath
    a Steel Sky, Flight of the Amazon Queen, Lure of the Temptress,
    Drascula), unchanged, each with its own readme and licence, and
    ScummVM's engine data (76 MB). Please keep the readmes with the games:
    their licences ask for that.
- mac/nano-usb-log.sh: for the USB serial test, on the Mac.
- sunday-SHA256SUMS.txt: the Sunday kit's check numbers (the script checks
  that the kit on the iPod still matches them).
- LICENSES/: the licence texts; SOURCES.txt: where the source code is.
- SHA256SUMS.txt: check numbers; the script checks them by itself.

Nothing here is ever written to the iPod's storage by Linux or Rockbox:
their storage driver can only read. Saved games, settings and Bluetooth
pairings stay in memory and are gone when Linux ends. No restore, DFU or
flashing is involved anywhere. Never use ./start install, deploy, boot or
nanoboot.

STEP 1: CHECK THE FOLDER (Mac, iPod unplugged)

    cd /path/to/extras-all && shasum -a 256 -c SHA256SUMS.txt

Every line should end in OK.

STEP 2: BACKUP (stop here if it fails)
Put the iPod in Disk Mode and wait until Finder shows it. In Terminal:

    source ~/nano7/env.sh
    cd ~/nano7/nano7kit
    ./start nabase status
    ./start nabase backup

Continue only if the last line is NABASE_BACKUP_OK.

STEP 3: THE ONE COPY (in the same Terminal window, straight after step 2)
Type "sh " (with a space), drag copy-extras.sh from this folder into the
Terminal window, press Enter:

    sh /path/to/extras-all/copy-extras.sh

It refuses to start unless step 2 finished in the last 2 hours, uses the
iPod that the backup found, and only goes on if the Sunday kit is on that
iPod exactly as copied (every kit file checked). It checks there is room:
about 136 MB plus 10 MB to spare. It keeps a copy of anything it replaces
in ~/nano7-tests/ipod-originals/extras-all/ and reads back every file it
copies. It takes a few minutes. The last line should be EXTRAS_COPY_OK.
Then eject the iPod in Finder. If it says STOPPED, nothing more was
changed: send the Terminal text. Running it again is safe.

To look without changing anything (iPod in Disk Mode, within 2 hours of
a backup):

    sh /path/to/extras-all/copy-extras.sh --check

STEP 4: THE TESTS
SUNDAY_RUNBOOK.md, "Part 4: extras", M1 to M9 (the same tests as the old
separate extras, in one order).

STEP 5: PUT EVERYTHING BACK (when you are done with the extras)
Backup gate (step 2), then:

    sh /path/to/extras-all/copy-extras.sh --undo

The last line should be EXTRAS_UNDO_OK: the extras are off and every
Sunday kit file on the iPod matches the kit again. Do this before the
Sunday kit's own --undo.

If the iPod freezes: hold Home and Power together until it restarts
(nothing on it was changed).
