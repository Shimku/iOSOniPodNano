# ScummVM (freeware games optional, untested on a real iPod)

The ScummVM tile on the home screen runs four classic point-and-click
adventures that the ScummVM team distributes as freeware, on the iPod's
screen held sideways (Home on the right), with the touch panel as the
mouse, the iPod's buttons for the game's keys, and sound through the same
driver and ear-safety ceiling as everything else. Nothing is ever written
to the iPod.

## Parts

- ScummVM 2026.4.0 (GPL-3.0-or-later), downloaded at build time and
  checked by SHA-256 (`scummvm.mk`). Only the four engines the games need
  are unpacked and built (`sky`, `queen`, `lure`, `drascula`), with every
  optional library switched off (no MP3, Ogg, FLAC, FluidSynth, network,
  cloud, TTS or update check); AdLib music is ScummVM's own built-in
  emulator. Built with `tools/musl-c++` (GCC's C++ compiler with musl, no
  exceptions, unused code removed). The program is 3.5 MB; the home
  screen's RAM disk holds it packed with xz (1.1 MB) and the tile unpacks
  it into `/tmp/scummvm` only while a game runs, then deletes it. This is
  what keeps Chat's 42M model fitting with Bluetooth off.
- `nano7_backend.cpp` (ours, GPL-3.0-or-later): ScummVM's "system" for the
  iPod: the game's 320 x 200 picture scaled to 384 x 240 in the middle of
  the 432 x 240 screen (ScummVM's menus use the full screen), the pointer,
  touch and buttons, timers, threads and locks, the sound mixer, and the
  memory and control counts printed when it ends.
- `nano7_sound.c` (ours, GPL-3.0-or-later): ScummVM mixes at 22050 Hz; a
  thread plays it at 44100 Hz through `sound/nanosnd.h`, so it goes to the
  wired output or, while headphones are connected, to Bluetooth, at the
  iPod's volume and never above -20 dB (the kernel and `btpcm` keep that
  ceiling, not ScummVM). If the output goes away (headphones switched
  off), it opens the sound again and carries on.
- `scummvm_start.c` (ours, GPL-3.0-or-later): the tile program
  (`/bin/scummvm`): checks the game files, the memory, shows the chooser
  and the pages, unpacks the program and starts the game.

## Games

All four come from scummvm.org/games (the "Freeware" downloads; `make
scummvm-games` downloads them, checks each zip's SHA-256 against the one
the site lists, and puts them in `$(OUT)/scummvm-games/`). They are not in
this repository; the kit's optional extra carries them, unmodified, with
their readmes and licences.

| Game | Download | Licence (in the archive) | Needs free |
| --- | --- | --- | --- |
| Beneath a Steel Sky (floppy) | `BASS-Floppy-1.3.zip` | Revolution Software's freeware licence in `readme.txt`: free to pass on, readme and notices kept | 12 MB |
| Flight of the Amazon Queen (floppy) | `FOTAQ_Floppy.zip` | John Passfield and Steve Stamatiadis' freeware licence in `readme.txt`: the same terms | 11 MB |
| Lure of the Temptress (English) | `lure-1.1.zip` | Revolution Software's `LICENSE.txt`: the same terms | 11 MB |
| Drascula: The Vampire Strikes Back (English) | `drascula-1.0.zip` | Alcachofa Soft's licence in `readme.txt`: the same terms | 18 MB |

Each licence allows giving the game away on any medium, and as part of a
larger collection, if the readme or licence and the copyright notices stay
with it; no fee may be charged for the game itself. ScummVM's own data
files for the four engines (`sky.cpt`, `queen.tbl`, `lure.dat`,
`drascula.dat`, GPL-3.0 with ScummVM) go in `engine-data`.

On the iPod: `Apps/Data/ScummVM/sky`, `queen`, `lure`, `drascula` (each
game's files exactly as in its zip; names must keep their capitals) and
`Apps/Data/ScummVM/engine-data`. Any subset works: the tile shows a
chooser of the games it finds (Play: the first). Before starting, the
needed files' size and CRC-32 are checked (0.13 s for Sky in NanoEmu). No games: a "No ScummVM games" page
says where to copy them; a missing or damaged file: a "Game file problem"
page naming it. Any button then goes back. `scummvm sky` (or `queen`,
`lure`, `drascula`) starts one from the shell.

Saved games and ScummVM's settings go to `/tmp/scummvm` (RAM); they are
gone when Linux ends. ScummVM opens the game files only for reading, and
the iPod's files are mounted read-only anyway.

## Controls

| Control | What it does |
| --- | --- |
| tap | move the pointer there and click (walk, look, use, talk) |
| press and hold (half a second) | right click (each game's second action or menu) |
| slide | move the pointer (in ScummVM's menus: drag, for sliders and lists) |
| Power | ScummVM's menu: Save, Load, Options, Return to Launcher, Quit |
| Play/Pause | Escape (skip a cut scene; back out of a menu) |
| Volume + | Sky: skip a line of speech (.); Queen and Drascula: space; Lure: nothing |
| Volume - | the game's own menu: Sky F5, Queen F1 (journal), Lure F5, Drascula F10 |
| Home | held 2 s: back to the iPod (as everywhere) |

Quit in the Power menu ends the game and the home screen comes back. At
the end the log says how many pictures were drawn, the peak memory and
which controls were used.

## Memory

The tile needs, free: the unpacked program (3.4 MB) + 3 MB for the rest
(sound, screen buffers, the menus) + the game's own share, which was
measured in NanoEmu (ScummVM's peak less its code) and rounded up by
about 1 MB: Sky 4.2 (5) MB, Queen 2.8 (4), Lure 3.2 (4), Drascula 9.6
(11). So Sky needs 12 MB, Queen and Lure 11, Drascula 18. With less, a
"Not enough memory" page (turn Bluetooth off, or restart Linux).

In NanoEmu with the iPod's memory: about 44 MB free when the tile starts
with Bluetooth off, about 7 MB less with Bluetooth on and headphones
connected; every game fits either way. With memory taken until only
1 MB more than each game's figure is left, each game starts and runs.

## Test

`make scummvm-test` (about 10 minutes; `tests/scummvm_emu.py`):

- play: Bluetooth off; the tile, the chooser, the file check, Beneath a
  Steel Sky's intro; tap, press and hold, slide, Volume - and Play each
  change the picture; the intro music on the wired output with the codec
  at the -20 dB ceiling; save in the Power menu (files only in
  `/tmp/scummvm/saves`), walk away, load: the picture is back as saved;
  Quit back to the home screen; only the saves and settings are left in
  RAM, the iPod still read-only, the flash file unchanged
- games: Queen, Lure and Drascula each start, react to a tap and a press
  and hold, and quit from the Power menu
- bt: Bluetooth on, NanoEmu's pretend headphones connected: Sky's music
  reaches the headphones, peaking below -20 dBFS; stopping it from outside
  (SIGTERM) ends it cleanly
- lowest: memory taken until just enough is left: every game runs
- lowmem, missing, damaged: the three pages, a button goes back

Screenshots in `$(OUT)/scummvm-test/shots`.

`make scummvm-speed` plays each game for about a minute in NanoEmu with
`-icount shift=0` (one instruction per nanosecond of guest time), so
ScummVM's processor time gives the instructions per second of play:

| Game | Pictures in about 1 min | Instructions per second of play | 342 MHz | 684 MHz |
| --- | --- | --- | --- | --- |
| Beneath a Steel Sky | 783 in 65.6 s | about 39 million | 12% to 23% | 6% to 12% |
| Flight of the Amazon Queen | 747 in 65.2 s | about 37 million | 11% to 22% | 5% to 11% |
| Lure of the Temptress | 818 in 65.3 s | about 32 million | 9% to 19% | 5% to 9% |
| Drascula | 708 in 60.9 s | about 38 million | 11% to 22% | 6% to 11% |

The last two columns are an **estimate (not measured)** of the share of
the iPod's processor the game would use, if it does 0.5 to 1 instructions
per clock. These games run at a fixed speed (about 12 pictures a second),
so the estimate says there is plenty of room, not that they run faster.
The real figure also depends on memory speed and caches, which NanoEmu
does not model.

## Not tested on a real iPod

Everything. In particular: the real speed (above is an estimate), how
tapping and pressing feel on the real touch panel, the sound timing on
the real codec and real headphones, and the real memory left under Linux
on the device.
