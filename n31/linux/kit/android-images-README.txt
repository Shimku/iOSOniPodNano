Android images for the Android tile (android-images-6)
=======================================================

Only use this on your own iPod.

This makes the Android images (1.6, 2.2, 2.3, 4.0, and 4.2.2 if you want
it) on this Mac again and copies them to the iPod's Android folder, where
the Android Home tile lists them. The iPod's iOS/linux.bin is not touched
(the OS tiles kit does that). Use it with os-tiles-12.

YOUR APPS: Android/apps ON THE iPod (new, 5 Dec)
Apps are yours to choose now, in Finder, with the iPod in Disk Mode:
- Add an app: drag its .apk file into the iPod's Android/apps folder. It is
  one of Android's apps from the next start on (in every version it runs
  on; a version too old for it just leaves it out).
- Remove one: delete its file from Android/apps.
- Hide a built-in app: a text file Android/hide.txt with one name a line,
  for example
      Browser
      Calculator
  Names as Android's own files call them: Browser, Calculator, AlarmClock
  (Clock in 1.6 and 2.2) or DeskClock (Clock in 2.3 and 4.x), LatinIME
  (the keyboard), Term; "Clock" and "Keyboard" work too, in any case. The
  ones Android needs to start (launcher, Settings, the providers, setup)
  stay, and the start-up lines say so.
Nothing is installed: Android reads the apps from the iPod (read-only) at
every start, as it reads everything else. Each app adds a little to the
start time (Android prepares its code at every start here), so fewer is
faster.
The copy step puts three there: Frozen Bubble, Replica Island (Google's own
open-source platform game) and OpenSudoku, from F-Droid. Three more wait in
this folder's more-apps/ (downloaded by step 1, each checked against
F-Droid's SHA-256): Notepad, Arity (a calculator) and Blockinger (2.2 and
up). Drag any of them into Android/apps if you want them. Any other .apk
can go there too: old releases need old builds (F-Droid's archive keeps
them).

What else is new in these images (5 Dec, after the eighth and ninth iPod tests)
- Home always works: Android's lock screen is made to answer "set up"
  (a timing race could leave Home dead for a whole start), and 4.0 and 4.2
  have no lock screen (os-tiles-12's README says why).
- Built-in apps: Android's own Browser, Calculator, Clock, Settings, Music,
  Dev Tools, Spare Parts (not 4.x) and Gestures Builder (1.6), and the
  keyboard (not 4.2). Music finds no songs (there is no SD card). With the
  three games that makes 9 to 11 apps. The F-Droid apps are no longer
  inside the images: they are in Android/apps, see above.
- 4.0 and 4.2: no more red flashing borders. Google's SDK images are
  developer builds, which flash the screen's edge red whenever an app's
  main thread waits for storage (on the iPod: all the time) and write a
  report of each case. persist.sys.strictmode.disable=true turns both off.
- 4.0 has its keyboard again (tap a text field, as in the Browser's
  address bar). It had been left out when 4.0 ran out of memory with it;
  with the low memory killer (os-tiles-10) it fits. At the iPod's speed in
  the emulator: home 64 s with it (72 s without), the keyboard up 5 s
  after a tap, every key check passed, one background app (Clock) closed
  for memory, as Android does on a phone. 4.2 still has none: with it, its
  Home key took over 30 s to answer instead of 2.
- Emulator, every release with two apps in Android/apps and a hide.txt:
  every check passed (start from the tile, home screen, Play, Power,
  touch, Volume, Home, sound, the apps, Frozen Bubble opened from the
  folder). At the iPod's speed, 4.0 reached its home screen in 64 s and
  4.2 in 57 s (kit-10's 4.0, with the apps inside the image: 125 s).
Measured in the emulator only; the iPod test will tell.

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
    cd ~/nano7-tests/android-images-6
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
    sh mac/make-android-images.sh                  (1.6, 2.2, 2.3 and 4.0)
    sh mac/make-android-images.sh 1.6 2.2 2.3 4.0 4.2   (and 4.2.2)
    sh mac/make-android-images.sh 2.3              (only one)
It ends with ANDROID_IMAGES_OK and says for each image whether it is the
same file as the one tested in the emulator.

STEP 2: COPY (iPod in Disk Mode, after a fresh backup; os-tiles-12 first)
    cd ~/nano7/nano7kit-nabase && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd ~/nano7-tests/android-images-6
    sh copy-android-images.sh --check
    sh copy-android-images.sh                      (ends ANDROID_IMAGES_COPY_OK)
    diskutil eject /Volumes/IPOD
Each image it replaces is kept on the Mac first
(~/nano7-tests/ipod-originals/android-images-6/). An image already the
same is left as it is; images on the iPod that were not built here are
left alone, and so are your own apps in Android/apps.

STEP 3: TRY IT
Android tile, pick a version. Then: Play opens the menu, Power is Back,
tap the app list button (Frozen Bubble is in it), Home goes back to the
home screen. Hold Home 2 s: back to the iPod.

PUTTING IT BACK
    sh copy-android-images.sh --undo   (the images and the app that were there before)
