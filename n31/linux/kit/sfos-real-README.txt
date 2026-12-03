Sailfish OS 1.1.6.27 on the iPod: the real Jolla home screen (sfos-real-extra-5)
================================================================================

New in sfos-real-extra-5 (after the fourth iPod test, 3 Dec)
- Jolla's own translations (all-translations-pack, from the same Jolla
  repository) are in the image now: Settings and the other Jolla parts show
  their names instead of "!!applications", "!!system_settings". The
  image is 0.9 MB bigger.
- It expects os-tiles-7's linux.bin (684 MHz by default: about 7 frames a
  second on the iPod at 684 MHz against about 4 at 342, estimated by eye).
- Renderer: Sailfish draws everything in software, with softpipe (Mesa's
  simple renderer). Mesa's faster renderer, llvmpipe, is in the image too
  but is not ready: Jolla's build of it assumed NEON and died on this CPU
  ("Illegal instruction"); the image maker now patches its LLVM settings
  to the iPod's CPU (VFPv4, 16 registers, no NEON), and then it starts,
  but opening Settings makes LLVM 3.3 stop with an internal error
  ("Mapped to new node!") and the home screen restarts (emulator, 3 Dec).
  Leave it off: don't make a file named llvmpipe in the Sailfish folder.

Only use this on your own iPod. Never on your friend's iPod.

This puts a real, older Sailfish OS behind the Sailfish Home tile of the
OS tiles kit (os-tiles-7): Jolla's own Sailfish OS 1.1.6.27 (2015)
programs, running on the nano under Linux. You see Jolla's home screen
(lipstick with the Jolla home, Silica look), its app launcher, its
switcher with the clock and status icons, and Jolla Settings starts.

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

EMULATOR RESULTS (measured in NanoEmu, 2 Dec 2026, six runs with
os-tiles-3's linux.bin and one with os-tiles-5's, all passing; 56 MB
compressed swap in RAM, tests/sfreal_tile_emu.py)
- Tap the Sailfish tile: Linux goes straight to Sailfish (no Linux home).
  Jolla's compositor is up 5 to 35 s later (six runs); the home screen
  with its wallpaper and the launcher row (People, Gallery, Settings) is
  drawn by about 60 s.
- While it starts, status lines at the bottom of the screen show the time,
  free memory and the last kernel message; they go away a minute after
  the compositor is up.
- Free memory (MemAvailable) at the home screen: about 23 MB, swap used
  20 of 56 MB. lipstick (the home screen) uses 28 MB of RAM plus 18 MB
  of swap.
- Settings: tap it in the launcher. The switcher shows a Settings card
  with a progress ring, jolla-settings is running 22 s after the tap, and
  its main page (Accounts, system settings, applications) comes up and
  stays. With it open: MemAvailable 16 to 20 MB, swap left 7 to 10 MB.
- Swipe in from the right edge: Settings goes to the switcher as a live
  card (its cover), next to the launcher row.
- No "illegal instruction" crash, no out-of-memory kill, no kernel panic.
- Hold Home 2 s: the iPod restarts into the iPod software.
- The image is made the same way every time (same check number twice).

KNOWN PROBLEMS
- Fixed in this kit: Settings showing its cover (white, a large Settings
  icon) instead of its page. Silica only marks its cover window as a
  cover when Qt's platform is called "wayland"; the first kit started
  apps as "wayland-egl" (the same Qt client under another name).
- The switcher card's background is black, not see-through (Silica says
  the cover window was made without an alpha channel).
- Settings has only the parts that are installed (Accounts,
  Applications, System settings).
- No Jolla wallpaper: Jolla's ambience packages are not in this
  release's repository, so the kit uses its own plain blue wallpaper.
- Very slow: the system swaps a lot; expect waits of a minute.
- Memory is the limit: with Settings running only 7 to 10 MB of swap
  is left. Opening a second app will probably run out (estimated, not
  tried).
- Contacts and Gallery are in the image but were not tested.
- Icons are the 540-pixel phone size (no smaller set in the theme).
- No phone, network, sound or notifications. The clock starts at
  1 January 1970 (Linux on the iPod does not know the time).
- Home, Volume and Power: no visible effect seen in the emulator (Jolla's
  phones had no Home key: to leave an app, swipe in from the side edge).
  Power does not turn the screen off (on purpose: Jolla's mce has no backlight
  to drive on the nano, so the screen stays on).
- Nothing has run on a real iPod yet.

WHAT IS IN THIS FOLDER
- copy-sfos-real.sh: puts the image on the iPod as Sailfish/sailfish.sqfs
  (keeps a copy of any image that was there on the Mac), and --undo puts
  that one back. Needs os-tiles-7 on the iPod first.
- mac/make-sfos-real-image.sh: makes the image on this Mac (mksfreal.py
  does the work; downloads 349 Jolla packages, about 114 MB, the first
  time; the image is about 170 MB).
- mac/rpms.lock: the packages, their Jolla URLs and SHA-256.
- mac/sfreal-nano.tar.xz (0.1 MB): start script, touch fix, app starter,
  wallpaper, D-Bus rule, rebuilt zlib/libpng. Sources in src/ (and
  src/build-open-libs.sh builds the programs in it again).
- mac/IMAGE-SHA256SUMS.txt: the image the emulator tests used; the
  script says whether yours is the same file.
- tiles-SHA256SUMS.txt: os-tiles-7's check numbers (its linux.bin).
- LICENSES/, SOURCES.txt, SHA256SUMS.txt.

TO LEAVE SAILFISH
Hold Home for 2 seconds: the iPod restarts into the iPod software.
Nothing is saved: Sailfish runs from a read-only image and everything it
writes stays in memory.

STEP 0: THE MAC'S TOOLS (Mac, iPod unplugged, once)
    source ~/nano7/env.sh
    cd ~/nano7-tests/sfos-real-extra-5
    shasum -a 256 -c SHA256SUMS.txt
    sh mac/make-sfos-real-image.sh --tools
If it says mksquashfs is missing: it also uses one that an android-images
kit's --build-tools made (a folder next to this one), else
sh mac/make-sfos-real-image.sh --build-tools, or with Homebrew
brew install squashfs. Homebrew's mksquashfs and the 4.6.1 that
--build-tools makes pack the same files differently; both images were
tested, and both count as "the same file as the tested build".

STEP 1: MAKE THE IMAGE (Mac, internet: 114 MB of downloads the first time; 0.7 MB if
sfos-real-extra-4's downloads are next to it)
    sh mac/make-sfos-real-image.sh
It ends with SFOS_REAL_IMAGE_OK.

STEP 2: COPY (iPod in Disk Mode, after a fresh backup)
os-tiles-7 must already be on the iPod (its copy-os-tiles.sh). Then:
    cd ~/nano7/nano7kit-nabase && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd ~/nano7-tests/sfos-real-extra-5
    sh copy-sfos-real.sh --check
    sh copy-sfos-real.sh
It ends with SFOS_REAL_COPY_OK. Eject the iPod in Finder.

STEP 3: TRY IT
Tap the Sailfish tile on the iPod's Home Screen. Wait about a minute:
first Linux's messages, then the blue home screen with the status lines
at the bottom. The bottom row shows People, Gallery and Settings; tap
Settings and wait a minute. Photos at about 30 s, 1 and 2 minutes help,
and of whatever Settings shows.

PUTTING IT BACK
    sh copy-sfos-real.sh --undo      (the image that was there before, or none)
