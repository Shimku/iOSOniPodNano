The Game Boy Advance tile: optional extra
=========================================

Only after Part 4 (extras-all) is on the iPod: copy-extras.sh finished
with EXTRAS_COPY_OK. It has never run on a real iPod; it was tested in
the emulator only. Every speed figure for the iPod is an estimate.

What it is: a GBA tile on the home screen (the ten tiles are now in four
rows; Settings moved to the bottom row, on the left). It runs Game Boy
Advance games with gpSP, an emulator that turns the GBA's ARM code into
the iPod's own ARM code as it goes, and gpSP's open-source BIOS (no
Nintendo files). Two freely licensed games come with it: CASCADE7 (a
puzzle game, MIT licence) and nano7-check (our own check program: colour
bars, a box per button, a frame counter and a tone). Your own .gba files
can go in the same folder; the tile lists up to 8.

It never writes to the iPod. Saves (the game's battery save and the
menu's save state) are kept in memory only, until Linux ends.

Controls, iPod sideways, Home on the right:
  left half of the picture   D-pad: put a finger down and slide
  right half, upper / lower  B / A
  left strip / right strip   L / R
  Volume + / Volume -        A / B
  Play/Pause                 Start
  Power                      the menu: Resume, Select, Save state,
                             Load state, Quit
  Home                       held 2 s: back to the iPod (as everywhere)
Sound goes to the headphones at the iPod's volume, never above -20 dB,
or to Bluetooth headphones when they are connected.

Files
  iPod/iOS/linux.bin           Linux with everything from extras-all, the
                               110M Chat model support and the GBA tile
                               (replaces extras-all's linux.bin while you
                               test this)
  iPod/Apps/Data/GBA/CASCADE7.gba      the puzzle game (225 KB)
  iPod/Apps/Data/GBA/nano7-check.gba   the check program (2 KB)
  SHA256SUMS.txt   check numbers
  SOURCES.txt      where the source code and the games come from
  LICENSES/        licence texts (LICENSES/GBA/ for the new parts)

Steps (the same as SUNDAY_RUNBOOK.md, "Part 6: the GBA tile")

Step 1. Mac, iPod unplugged:
      cd /path/to/gba-extra && shasum -a 256 -c SHA256SUMS.txt
    Every line should end in OK.

Step 2. Backup gate (stop if the last line is not NABASE_BACKUP_OK):
      source ~/nano7/env.sh
      cd ~/nano7/nano7kit
      ./start nabase status
      ./start nabase backup
    Then in Finder: copy this folder's iPod/iOS/linux.bin into the iPod's
    iOS folder (Replace), and the folder iPod/Apps/Data/GBA into the
    iPod's Apps/Data folder. Eject. Never ./start install, deploy, boot
    or nanoboot.

Step 3. The checks, N1 to N5 (iOS app > Linux > Start Linux, sideways,
    Home on the right):
    N1. The home screen has ten tiles in four rows, GBA on the right of
        the third row. Tap GBA: a list with CASCADE7.gba and
        nano7-check.gba. Photo.
    N2. Tap nano7-check.gba. Colour bars, ten grey boxes, an orange
        square moving left to right, a tone in the headphones. Hold
        Volume +: the first box turns white and the tone goes up; hold
        Volume -: the second box, silence. Put a finger on the left half
        and slide right, left, up, down; tap the right half high and low,
        the far left and far right strips: each lights its box, and the
        green strip under it stays. Play lights Start. Power, Select:
        all ten green strips. Photo.
    N3. Power, Quit: a page with figures ("... frames a second (59.7 is
        full speed)", "processor busy ..."). Photo of it (it is the real
        speed). Any button goes back home.
    N4. GBA, CASCADE7.gba. Play (Start) through the title, A (tap the
        lower right) to start, slide on the left half to move the
        cursor, tap the lower right to drop a disc. Play a minute; note
        if the picture or the sound stutters. Power, Quit, photo of the
        figures page.
    N5. (Optional) Settings, Bluetooth on with your headphones as in
        Part 4 M5, then GBA, CASCADE7.gba, a minute, Power, Quit: photo
        of the figures. Home; Settings, Bluetooth off.
    Send back: the photos, and how the touch D-pad felt.

If something else shows ("Not enough memory", "Game file problem", "No
GBA games", "The game did not start"): a photo; any button goes back.

Step 4. Taking it off (when you are done, and always before
    copy-extras.sh --undo): backup gate, then in Finder copy
    extras-all/iPod/iOS/linux.bin into the iPod's iOS folder (Replace)
    (if the 110M of Part 5 is still on: llm110-extra/iPod/iOS/linux.bin)
    and delete the folder Apps/Data/GBA from the iPod. Then
      sh /path/to/extras-all/copy-extras.sh --check
    should list the extras with every line ending in "same as the
    extras" (the line for iOS/linux.bin too, unless Part 5 is on). Eject.
