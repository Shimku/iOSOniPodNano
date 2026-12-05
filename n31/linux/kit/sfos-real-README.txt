Sailfish OS 1.1.6.27 on the iPod: the real Jolla home screen (sfos-real-extra-9)
================================================================================

New in sfos-real-extra-9 (5 Dec, after the ninth iPod test)
- Sailfish no longer "freezes" after a few minutes left alone (most
  likely): its display service blanked the screen, which on this iPod just
  stops the picture and the touches. The never-blank setting was one try 4
  s after the display service started; now it is tried every 5 s until it
  takes (up to 5 minutes), with blank inhibit "stay on" too. The log says
  "display never blanks (mcetool, try N)".

Earlier (sfos-real-extra-8, 5 Dec, after the eighth iPod test)
- Apps open again. On the iPod (eighth test) Settings and Calculator hung
  with llvmpipe, the faster renderer, which kit-10 had made the default for
  everything. In the emulator at the iPod's speed the same thing ran out of
  memory: llvmpipe puts a copy of LLVM in every app, and with Settings
  open the 56 MB swap filled and 5 to 10 MB of memory was left. Now the
  home screen keeps llvmpipe (it got Sailfish to its home screen in about 2
  minutes on the iPod instead of about 7) and the apps draw with softpipe,
  the smaller one. Emulator at the iPod's speed (5 Dec): Settings opened
  and ran; then, one at a time, Calculator and Clock opened and drew
  (screenshots), each drawing with softpipe; nothing was killed for
  memory. Memory is still tight while an app starts (down to 6-8 MB for a
  moment, swap full), then about 21 MB free with the app open.
- An empty file softpipe or llvmpipe in the iPod's Sailfish folder still
  puts home and apps on that one renderer (llvmpipe for everything is what
  hung on the iPod).
- Close an app (swipe down from the top edge) before opening another, as
  before.
- It expects os-tiles-11's linux.bin or later.

Earlier (sfos-real-extra-7, 4 Dec, after the seventh iPod test)
- llvmpipe is the default now. On the iPod Sailfish reached its home
  screen in about 7 minutes with softpipe and about 2 with llvmpipe, and
  felt much snappier once up. An empty file named softpipe in the iPod's
  Sailfish folder goes back to softpipe (take it away again afterwards).
  The Settings freeze you saw with llvmpipe: in the emulator at the iPod's
  speed llvmpipe drew the home screen and opened Settings (21 s), so it
  may have been memory; see the next point.
- Jolla's own Calculator, Clock (with its alarm screen) and Notes, from
  Jolla's 1.1.6.27 apps repository (the first time the image maker uses
  it; about 2 MB more to download). They are on the home screen now, in
  place of People, Gallery and Settings, which are in the app grid (swipe
  up). Emulator: each opens and draws when it is the only app open; with
  Settings still open, Calculator was "not responding" for a while and
  Clock did not come up: Sailfish has room for one app at a time here.
  Close an app (swipe it down from the top) before opening another.
- The date is right now (os-tiles-10 reads the iPod's clock).
- Not done: Jolla's real wallpapers (ambiences). They are in Jolla's
  repository, but set directly as the home picture the home screen stayed
  black in the emulator (Jolla's home screen expects the picture prepared
  for its screen size by a service that does not run here). The wallpaper
  stays our own plain one for now.
- It expects os-tiles-10's linux.bin.

Earlier (sfos-real-extra-6, after the fifth iPod test, 3 Dec)
- llvmpipe, Mesa's faster renderer, works now (in the emulator), as a
  choice: an empty file named llvmpipe in the iPod's Sailfish folder
  switches to it; take it away to go back to softpipe, the default.
  Jolla's build of it carries LLVM 3.3 with its self-checks on. One of
  them stopped LLVM when Settings opened ("Mapped to new node!"); LLVM's
  own developers deleted that check in LLVM 3.4 as wrong ("it is possible
  for a node to be put in the map before being processed"). The image maker now takes out that one check, so LLVM 3.3
  does what 3.4 does there, as well as giving it the iPod's CPU features
  (no NEON, 16 VFP registers) as before.
  Emulator (3 Dec): with llvmpipe, Sailfish starts, Settings opens, the
  swipes work, no crash and no LLVM check fails; its screenshots match
  softpipe's (the only differences are in the status lines' text). At
  the iPod's instruction speed it starts more slowly (the compositor 22 s
  after Start against 9 s), because llvmpipe compiles its drawing code
  first. In that slower run the test's tap on Settings did not open it
  (it did in every normal-speed run): Settings may need a second tap.
  Whether it then draws faster than softpipe the emulator cannot say: try
  it on the iPod and compare.
- It expected os-tiles-9's linux.bin.

Earlier (sfos-real-extra-5, after the fourth iPod test)
- Jolla's own translations (all-translations-pack): Settings shows
  "System settings", "Applications", "Accounts" (checked on the iPod, 3 Dec,
  about 11 frames a second at 684 MHz by eye).

Only use this on your own iPod. Never on your friend's iPod.

This puts a real, older Sailfish OS behind the Sailfish Home tile of the
OS tiles kit (os-tiles-10): Jolla's own Sailfish OS 1.1.6.27 (2015)
programs, running on the nano under Linux. You see Jolla's home screen
(lipstick with the Jolla home, Silica look), its app launcher, its
switcher with the clock and status icons, and Jolla Settings starts.

It is slow and it is tight on memory. It has run on an iPod (3 Dec,
sfos-real-extra-5: the home screen, the launcher and Settings, about 11
frames a second at 684 MHz by eye); every other figure below is from the
emulator (NanoEmu, measured there), not from an iPod.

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
  that one back. Needs os-tiles-10 on the iPod first.
- mac/make-sfos-real-image.sh: makes the image on this Mac (mksfreal.py
  does the work; downloads 349 Jolla packages, about 114 MB, the first
  time; the image is about 170 MB).
- mac/rpms.lock: the packages, their Jolla URLs and SHA-256.
- mac/sfreal-nano.tar.xz (0.1 MB): start script, touch fix, app starter,
  wallpaper, D-Bus rule, rebuilt zlib/libpng. Sources in src/ (and
  src/build-open-libs.sh builds the programs in it again).
- mac/IMAGE-SHA256SUMS.txt: the image the emulator tests used; the
  script says whether yours is the same file.
- tiles-SHA256SUMS.txt: os-tiles-10's check numbers (its linux.bin).
- LICENSES/, SOURCES.txt, SHA256SUMS.txt.

TO LEAVE SAILFISH
Hold Home for 2 seconds: the iPod restarts into the iPod software.
Nothing is saved: Sailfish runs from a read-only image and everything it
writes stays in memory.

STEP 0: THE MAC'S TOOLS (Mac, iPod unplugged, once)
    source ~/nano7/env.sh
    cd ~/nano7-tests/sfos-real-extra-9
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
os-tiles-10 must already be on the iPod (its copy-os-tiles.sh). Then:
    cd ~/nano7/nano7kit-nabase && ./start nabase backup     (ends NABASE_BACKUP_OK)
    cd ~/nano7-tests/sfos-real-extra-9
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
