# The Sunday kit

One folder with everything for the first iPod tests, laid out the way the
files go on the iPod, and one script that copies them (plain file copies,
the "copy route"; no install, restore or firmware step).

    sunday-all/
      copy-to-ipod.sh            the copy step (below)
      SHA256SUMS.txt             every file in the kit
      README.txt                 the steps for the iPod
      iPod/Apps/iOS.nanoapp/     the iOS app (NanoApps, Save Changes switch,
                                 nanort and Linux rows, storage map for Linux)
      iPod/iOS/nanort.bin        nanort with the 42M Tiny LLM
      iPod/iOS/linux.bin         this folder's build (make)
      iPod/Apps/Data/Doom/freedoom1.wad          Freedoom 0.13.0 (BSD)
      iPod/Apps/Data/TinyLLM/tllm42M-4bit.bin    for Chat (tinyllamas, MIT)
      extras/test-screen/nanort.bin              nanort's test screen
      LICENSES/                  Freedoom's COPYING and CREDITS, the models'
                                 MIT licence, where the sources are

`make kit KIT=folder TLLM_MODELS=folder-with-tllm42M.bin` makes the Linux
part (linux.bin, the WAD, the 4-bit model, LICENSES, the script). The iOS
app and nanort.bin come from their own branches (see SOURCES.txt). None
of the models or game data is kept in this repository.

`copy-to-ipod.sh` (POSIX sh, runs with the Mac's /bin/sh):
- refuses unless `./start nabase backup` (nano7kit) finished in the last 2
  hours, and uses the iPod where that backup found it (normally
  /Volumes/IPOD), checking it is a mounted disk with `iOS` and `Apps`;
- checks every kit file against SHA256SUMS.txt and the free space first;
- keeps the iPod's copy of every file it replaces in
  `~/nano7-tests/ipod-originals/sunday-all/<time>/` (checked) before it
  changes anything; files already the same are left alone;
- copies each file under a temporary name, renames it, reads it back and
  checks it, without macOS extra data (`cp -X`, no `._` files);
- `--check` only compares; `--test-screen` swaps in the test screen;
  `--undo` takes the kit's files off and puts the kept copies back.

`make kit-test` runs it on a stand-in iPod folder (tests/kit_copy_test.sh;
`SHELLS="dash bash"` for more shells): copy, second copy, check, test
screen and back, undo back to the same files and folders as before, and
the refusals (no backup, an old backup, a backup of another disk, a
damaged kit, no iPod, a plain folder). Not tested: a full iPod disk (the
free-space check), and the real Mac (only dash and bash in POSIX mode).
