Android images for the Android tile (android-images-3)
=======================================================

Only use this on your own iPod.

This makes the Android images (1.6, 2.2, 2.3, 4.0) on this Mac again and
copies them to the iPod's Android folder, where the Android Home tile of
the OS tiles kit (os-tiles-4) lists them. The iPod's iOS/linux.bin is not
touched (the first Android kit's copy step replaced it; this one does not).

What is new in these images
- The Home key works in 2.2, 2.3 and 4.0. Before, it did nothing in every
  release (found in the emulator, 2 Dec): the images left out the SDK's
  small first-start app (SdkSetup), which marks the device as set up;
  Android ignores Home on a device that is not set up. It is kept now;
  it runs for a moment at every start and switches itself off.
- 1.6 is as before (Home does nothing there; Power is Back, Play is
  Menu): with SdkSetup, 1.6's keys and touches stopped working in 2 of 3
  emulator starts, so it is left out of 1.6.
- 4.0: the home screen comes up (os-tiles-4's linux.bin asks for it if it
  does not show 15 s after Android has started; 4.0 waited forever when
  the first-start app switched itself off on a slow start).
Measured in NanoEmu only (the emulator), not yet on an iPod. The first
iPod test (2 Dec: os-tiles-3, an older 1.6 image made before these, at
684 MHz) stayed on a black screen and hold Home did nothing; next: these
images at 342 MHz (os-tiles-4's default) with the USB log on.

Nothing from Google comes with this folder: each zip is downloaded from
dl.google.com/android/repository/ and checked against the sha1 Google
lists for it, then turned into one read-only squashfs file per release
on this Mac. If the first Android kit's folder (android-extra) is still
on this Mac, its downloads are used instead of downloading again (still
checked): it looks in ../android-extra/dl, ~/nano7-tests/android-extra/dl,
~/Downloads/android-extra/dl and ~/Desktop/android-extra/dl, or set
ANDROID_DL_FROM=/path/to/android-extra/dl.

STEP 0: THE MAC'S TOOLS (once)
    source ~/nano7/env.sh
    cd ~/nano7-tests/android-images-3
    shasum -a 256 -c SHA256SUMS.txt
    sh mac/make-android-images.sh --tools          (ends with ANDROID_TOOLS_OK)
If something is missing: brew install squashfs e2fsprogs, or
sh mac/make-android-images.sh --build-tools

STEP 1: MAKE THE IMAGES (internet unless the old downloads are found)
    sh mac/make-android-images.sh                  (all four, about 245 MB)
    sh mac/make-android-images.sh 2.3              (only one)
It ends with ANDROID_IMAGES_OK and says for each image whether it is the
same file as the one tested in the emulator.

STEP 2: COPY (iPod in Disk Mode, after a fresh backup; os-tiles-4 first)
    cd ~/nano7/nano7kit-nabase && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd ~/nano7-tests/android-images-3
    sh copy-android-images.sh --check
    sh copy-android-images.sh                      (ends ANDROID_IMAGES_COPY_OK)
    diskutil eject /Volumes/IPOD
Each image it replaces is kept on the Mac first
(~/nano7-tests/ipod-originals/android-images-3/). An image already the
same is left as it is; images on the iPod that were not built here are
left alone.

STEP 3: TRY IT
Android tile, pick a version. Then: Play opens the menu, Power is Back,
tap the app list button, Home goes back to the home screen (2.2 and up).
Hold Home 2 s: back to the iPod.

PUTTING IT BACK
    sh copy-android-images.sh --undo   (the images that were there before)

Emulator results (NanoEmu, the 62 MB level, 2 Dec; the same with
os-tiles-3's and os-tiles-4's linux.bin; tests/android_tile_emu.py: start
from the tile, home screen, Play, Power, touch, Volume, Home from the app
list, sound, ear-safe level, hold Home):
    1.6  14 of 15 (Home does nothing, as said above)
    2.2  15 of 15 (with os-tiles-3's: Home also worked in 4 more starts and
         failed once on a very slow start)
    2.3  15 of 15
    4.0  14 of 15 (after Back the menu stays drawn half-faded until the
         next touch; Back itself works)
Known: 4.0 is slow and short of memory (about 13 MB free at its home
screen, swap 40 of 55 MB).
