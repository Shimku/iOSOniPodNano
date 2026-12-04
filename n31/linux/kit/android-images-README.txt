Android images for the Android tile (android-images-4)
=======================================================

Only use this on your own iPod.

This makes the Android images (1.6, 2.2, 2.3, 4.0, and 4.2.2 if you want
it) on this Mac again and copies them to the iPod's Android folder, where
the Android Home tile lists them. The iPod's iOS/linux.bin is not touched
(the OS tiles kit does that). Use it with os-tiles-10.

What is new in these images (4 Dec, after the seventh iPod test, where all
four ran on the iPod)
- 1.6 has the SDK's setup app (SdkSetup) again, so its Home key works (with
  os-tiles-10, which also runs it once more after start). It had been left
  out after emulator runs that, it turned out, were made while the Mac slept.
- 4.0's home screen is clean: SystemUI is back. From 4.0 it also draws the
  wallpaper, and without it the home screen was drawn over old frames
  (the doubled clock and repeated icons on the iPod). The status bar is
  back too. Emulator: every check passed twice, home in 51 and 54 s.
- More apps:
  - Android's own: Music, Spare Parts, Dev Tools (1.6 also Gestures
    Builder). 2.2 has the keyboard again (typing in the Browser); 4.0 still
    has none: with it 4.0 ran out of memory at home.
  - Open-source apps from F-Droid's archive, builds that run on these old
    releases: Solitaire, Frozen Bubble, OpenSudoku, Notepad, Arity (a
    calculator), Replica Island (Google's own open-source platform game),
    and Blockinger (from 2.2). They are downloaded here from f-droid.org
    and checked against F-Droid's own SHA-256 (SOURCES.txt).
  Each app adds a little to the start time (Android prepares every app's
  code at each start here). Emulator, with os-tiles-10 and ten apps opened
  one after another: 1.6, 2.2 and 2.3 opened every one (Music, Spare Parts,
  Dev Tools, Blockinger, Arity, Frozen Bubble, OpenSudoku, Notepad, Replica
  Island, Solitaire); 4.0 opened seven (OpenSudoku and Notepad were running
  but had not drawn within 15 s). The cost: 4.0 now takes about twice as
  long to reach its home screen in the emulator (125 s, against 51 and 54 s
  without the added apps), as each app's code is prepared at every start.
- 4.2.2 (Jelly Bean) can be made too: sh mac/make-android-images.sh 4.2
  (about 120 MB more to download from Google). Emulator: home 64 s after
  Start, the keys mostly worked (Menu and Back as in 4.0); it is the
  heaviest here, an experiment.
Measured in the emulator only (NanoEmu); the iPod test will tell.

Nothing from Google comes with this folder: each zip is downloaded from
dl.google.com/android/repository/ and checked against the sha1 Google
lists for it, then turned into one read-only squashfs file per release
on this Mac. Zips downloaded before (by the first Android kit, or by
android-images-3) are used instead of downloading again: it looks up to
7 folders down in ~/nano7-tests, ~/Downloads and ~/Desktop, and uses a
copy only if its sha1 is Google's. Or set ANDROID_DL_FROM=/folder/with/zips.
(android-images-3 looked in the wrong place and downloaded everything
again; found on Nikita's Mac, 3 Dec.)

STEP 0: THE MAC'S TOOLS (once)
    source ~/nano7/env.sh
    cd ~/nano7-tests/android-images-4
    shasum -a 256 -c SHA256SUMS.txt
    sh mac/make-android-images.sh --tools          (ends with ANDROID_TOOLS_OK)
If something is missing, on a Mac without Homebrew:
    sh mac/make-android-images.sh --build-tools    (makes mksquashfs 4.6.1
                                                    and debugfs here; ends
                                                    with ANDROID_TOOLS_OK)
or with Homebrew: brew install squashfs e2fsprogs. The two mksquashfs
versions pack the same files differently; both builds were tested, and
both count as "the same file as the tested build".

STEP 1: MAKE THE IMAGES (internet unless the old downloads are found)
    sh mac/make-android-images.sh                  (all four, about 245 MB)
    sh mac/make-android-images.sh 2.3              (only one)
It ends with ANDROID_IMAGES_OK and says for each image whether it is the
same file as the one tested in the emulator.

STEP 2: COPY (iPod in Disk Mode, after a fresh backup; os-tiles-5 first)
    cd ~/nano7/nano7kit-nabase && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd ~/nano7-tests/android-images-4
    sh copy-android-images.sh --check
    sh copy-android-images.sh                      (ends ANDROID_IMAGES_COPY_OK)
    diskutil eject /Volumes/IPOD
Each image it replaces is kept on the Mac first
(~/nano7-tests/ipod-originals/android-images-4/). An image already the
same is left as it is; images on the iPod that were not built here are
left alone.

STEP 3: TRY IT
Android tile, pick a version. Then: Play opens the menu, Power is Back,
tap the app list button, Home goes back to the home screen (2.2 and up).
Hold Home 2 s: back to the iPod.

PUTTING IT BACK
    sh copy-android-images.sh --undo   (the images that were there before)

Emulator results (NanoEmu, the 62 MB level, 2-3 Dec, os-tiles-3's,
-4's and -5's linux.bin, images from Homebrew's mksquashfs and from
--build-tools' 4.6.1 (the same files in both); tests/android_tile_emu.py:
start from the tile, home screen, Play, Power, touch, Volume, Home from the
app list, sound, ear-safe level, hold Home):
    1.6  14 of 15 every time (Home does nothing, as said above)
    2.2  15 of 15 in most runs. In 3 of 12 runs Android 2.2 did not act on
         one key press (Home once on a very slow start, Home once, Play
         once); the kernel's log shows each press and release reaching
         Android every time.
    2.3  15 of 15 every time
    4.0  14 of 15 every time (after Back the menu stays drawn half-faded
         until the next touch; Back itself works)
Known: 4.0 is slow and short of memory (about 13 MB free at its home
screen, swap 40 of 55 MB).
