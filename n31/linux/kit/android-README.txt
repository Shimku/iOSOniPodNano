Android from the iPod: the Android tile
=======================================

Only use this on your own iPod. Never on your friend's iPod.

This adds an "Android" tile to the Linux home screen. It lists the
Android versions on the iPod (1.6 Donut, 2.2 Froyo, 2.3.7 Gingerbread,
4.0.4 Ice Cream Sandwich) and starts the one you pick. Android runs
from a read-only image file in the iPod's Android folder; everything it
writes stays in memory and is gone when it ends. Nothing has run on a
real iPod yet: it was tested in NanoEmu (the emulator) only, so every
time and memory figure below is from the emulator.

No part of Android comes in this folder. You make the four image files
on this Mac (step 1) from Google's own Android SDK system images, which
the script downloads from dl.google.com/android/repository/ and checks
against the sha1 that Google lists for each file. By downloading them
you accept Google's Android SDK licence, as with Android Studio. Do not
share the image files you make.

WHICH VERSION (emulator results, 64 MB, Bluetooth off)
- 2.3.7 Gingerbread: try this one first. Home in about 55 s; buttons,
  touch, sound, Calculator, Settings, Browser (offline) and Clock work.
- 1.6 Donut: the fastest, home in about 25 s; buttons, touch and the
  four apps work, but memory is nearly full after them. No sound (there
  is no sound file in 1.6, so no click either).
- 2.2 Froyo: home in about 30 s; buttons, touch, sound and the apps
  work. To fit, this image has no on-screen keyboard. Sometimes (4 of
  about 30 emulator starts) 2.2 stops before the home screen; Linux then
  restarts Android's system part by itself, and the home screen comes
  about 20 s later (up to 3.5 minutes after Start in the worst case).
- 4.0.4 Ice Cream Sandwich: slow. Home in about 60 s; apps take 10 to
  25 s to open and every key takes a few seconds to show. To fit, this
  image has no on-screen keyboard and no status bar.
A short click plays when Android is ready (2.2 and later), about 35 to
65 s after the home screen appears: a sound check at the iPod's level.

CHAT WHILE THIS IS ON
This linux.bin has Android's kernel parts, which take about 1.5 MB of
the memory Chat uses. Measured in the emulator: the first Chat start
still picks the 42M (4-bit table) model; a second Chat start in the same
session picks the smaller 15M model. Everything else is the same.
"copy-android.sh --undo" puts the extras' linux.bin back (Chat as
before).

WHAT IS IN THIS FOLDER
- copy-android.sh: puts the files on the iPod (plain file copies,
  nothing else), keeps a copy on the Mac of anything it replaces, and
  takes everything off again (--undo), back to the extras exactly.
- iPod/iOS/linux.bin (6.2 MB): Linux with everything from extras-all
  plus the GBA tile (its games are in gba-extra; without them the tile
  says there are none) and the Android tile. It replaces the extras'
  linux.bin while you test.
- mac/make-android-images.sh: makes the Android images on this Mac
  (mkandroid.py and dexpatch.py do the work; files/ has the iPod's
  button and touch screen settings for Android).
- mac/IMAGES-SHA256SUMS.txt: check numbers of the images made on Linux
  for the emulator tests; the script says whether yours are the same.
- sunday-SHA256SUMS.txt, extras-SHA256SUMS.txt: the Sunday kit's and the
  extras' check numbers (the script checks that both are on the iPod as
  copied).
- LICENSES/: the licence texts; SOURCES.txt: where the source code is.
- SHA256SUMS.txt: check numbers; the script checks them by itself.

THE IPOD'S BUTTONS IN ANDROID
- Home: Android's Home.
- Power: Back.
- Play/Pause: Menu.
- Volume + and -: Android's volume (the iPod's own headphone level stays
  where Linux put it: it starts at -36 dB and never goes above -20 dB).
- The touch screen: touch, as on a phone.
- To leave Android: hold Home for 2 seconds. The iPod restarts into the
  iPod software (nothing was written, so nothing is lost or changed).
The screen stays on while Android runs (Android's "stay awake while
charging" setting, set by itself at each start).

STEP 0: THE MAC'S TOOLS (Mac, iPod unplugged, once)
Open Terminal. Type "cd " (with a space), drag this android-extra folder
into the Terminal window and press Enter, so that the first two lines
are exactly (with your folder's path):

    source ~/nano7/env.sh
    cd /path/to/android-extra

Check the folder first (every line should end in OK; if one does not,
stop and copy the folder from the Linux box again):

    shasum -a 256 -c SHA256SUMS.txt

Then:

    sh mac/make-android-images.sh --tools

If the last line is ANDROID_TOOLS_OK, go to step 1. Otherwise it says
what is missing: mksquashfs (4.6 or later, with lz4) or debugfs. Two
ways to get them; the first is less work if it works:

    brew install squashfs e2fsprogs

Homebrew no longer makes ready-made copies for macOS 13 on Intel, so on
this Mac brew builds both from source (it needs the Xcode command line
tools, may take a long time, and Homebrew says this setup is not
supported). If it fails, or you would rather not use brew:

    xcode-select --install
    sh mac/make-android-images.sh --build-tools

This downloads the release sources of lz4 1.10.0, squashfs-tools 4.6.1
and e2fsprogs 1.47.1 (about 8 MB, each checked by its SHA-256), builds
mksquashfs and debugfs inside this folder (tools/bin), and ends with
ANDROID_TOOLS_OK. Nothing is installed anywhere else.

STEP 1: MAKE THE ANDROID IMAGES (Mac, iPod unplugged, same Terminal
window as step 0, still in the android-extra folder)

    sh mac/make-android-images.sh

It downloads about 310 MB from Google (into dl/, kept for next time),
checks each file's sha1, and writes the four images into
images/iPod/Android/ (about 240 MB together). It needs about 1 GB of
free space while it runs (an estimate) and takes a few minutes. The last line should
be ANDROID_IMAGES_OK. For each image it says whether it is the same
file as the one tested in the emulator (if it differs, it was still
made from the same checked Google file; say so when you send results).
Only some versions, to save room on the iPod, for example only 2.3.7:

    sh mac/make-android-images.sh 2.3

STEP 2: CHECK THE IMAGES (Mac, iPod unplugged)

    ls -l images/iPod/Android/

It should list the images you made (android-2.3.sqfs is about 61 MB).
If step 1 ended in STOPPED or no ANDROID_IMAGES_OK, do not go on: send
the Terminal text.

STEP 3: BACKUP (stop here if it fails)
Put the iPod in Disk Mode and wait until Finder shows it. In Terminal:

    source ~/nano7/env.sh
    cd ~/nano7/nano7kit
    ./start nabase status
    ./start nabase backup

Continue only if the last line is NABASE_BACKUP_OK.

STEP 4: THE ONE COPY (in the same Terminal window, straight after step 3)
Type "sh " (with a space), drag copy-android.sh from this folder into
the Terminal window, press Enter:

    sh /path/to/android-extra/copy-android.sh

It refuses to start unless step 3 finished in the last 2 hours, uses the
iPod that the backup found, and only goes on if the Sunday kit and the
extras are on that iPod exactly as copied from this Mac (every file
checked). The GBA tile (Part 6) and the 110M (Part 5) must be off. It
checks there is room (the images plus 10 MB to spare), keeps the iPod's
linux.bin in ~/nano7-tests/ipod-originals/android-extra/, copies
linux.bin and the images (into a new Android folder on the iPod), and
reads back every file. The last line should be ANDROID_COPY_OK. Eject
the iPod in Finder. If it says STOPPED, nothing more was changed: send
the Terminal text. Running it again is safe.

To look without changing anything (iPod in Disk Mode, within 2 hours of
a backup):

    sh /path/to/android-extra/copy-android.sh --check

STEP 5: THE TESTS
SUNDAY_RUNBOOK.md, "Part 7: Android" (A1 to A6).

STEP 6: TAKE IT OFF (when you are done, and before copy-extras.sh --undo)
Backup gate (step 3), then:

    sh /path/to/android-extra/copy-android.sh --undo

The last line should be ANDROID_UNDO_OK: the extras' linux.bin is back,
the images and the Android folder are gone (a folder named Android that
was there before stays), and every Sunday kit and extras file on the
iPod matches again.

If the iPod freezes: hold Home and Power together until it restarts
(nothing on it was changed).
