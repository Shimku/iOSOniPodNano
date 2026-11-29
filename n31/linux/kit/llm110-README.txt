The 110M Chat model, streamed from flash: optional extra
========================================================

Only after Part 4 (extras-all) is on the iPod: copy-extras.sh finished
with EXTRAS_COPY_OK. It has never run on a real iPod; it was tested in
the emulator only. Every speed figure for the iPod is an estimate.

What it is: a bigger story model for the Chat tile, the 110M (110
million numbers; Chat's model now is the 42M). It writes better stories,
but it does not fit in the iPod's memory, so it reads most of itself
from the iPod's storage again for every word: about 33 MB per word. That
makes it slow: about 2 to 6 seconds per word by estimate (Bluetooth on:
about 2.4 to 7). Chat never uses it by itself. Chat starts with the 42M
as before and adds a line offering it; you type "big model" to use it
and "small model" to go back. Its answers stop after 60 words. Home
stops it at any time.

It never writes to the iPod: Linux only reads the model file.

Files
  iPod/iOS/linux.bin           Linux with everything from extras-all plus
                               the 110M in Chat (replaces extras-all's
                               linux.bin while you test this)
  iPod/Apps/Data/TinyLLM/tllm110M-q4.bin
                               the 110M model, every part in 4 bits
                               (about 59 MB)
  SHA256SUMS.txt   check numbers
  SOURCES.txt      where the source code and the model come from
  LICENSES/        licence texts

Steps (the same as SUNDAY_RUNBOOK.md, "Part 5: the 110M Chat model")

Step 1. Mac, iPod unplugged:
      cd /path/to/llm110-extra && shasum -a 256 -c SHA256SUMS.txt
    Every line should end in OK.

Step 2. Backup gate (stop if the last line is not NABASE_BACKUP_OK):
      source ~/nano7/env.sh
      cd ~/nano7/nano7kit
      ./start nabase status
      ./start nabase backup
    Then in Finder: copy this folder's iPod/iOS/linux.bin into the iPod's
    iOS folder (Replace), and this folder's
    iPod/Apps/Data/TinyLLM/tllm110M-q4.bin into the iPod's
    Apps/Data/TinyLLM folder. The iPod needs about 60 MB free. Eject.
    Never ./start install, deploy, boot or nanoboot.

Step 3. The checks, Z1 to Z4 (iOS app > Linux > Start Linux, sideways,
    Home on the right):
    Z1. Tap Chat. It starts as before with the 42M, and the text ends
        with "Also here: the 110M (4-bit) model ... To use it, type: big
        model". Photo.
    Z2. Type: big model, then Play. "Checking the 110M (4-bit) model
        file first" (it reads the whole 59 MB once; note how many
        seconds), then a "Slow: ..." paragraph with the estimate. Photo.
        Type a beginning, for example: the cat, then Play. Words appear
        slowly; wait for the two lines in square brackets at the end
        (60 words take a few minutes; Home stops it if it is far too
        slow). Photo of the two lines: they give the real speed.
    Z3. Type: small model, then Play: "Back to the 42M". Type a
        beginning, Play: fast as before. Home.
    Z4. (Optional) Settings, Bluetooth on with your headphones as in
        Part 4 M5, then Chat, big model, a beginning, Play. Photo of the
        two lines at the end. Home; Settings, Bluetooth off.
    Send back: the photos, the seconds the check took, and anything odd.

Step 4. Taking it off (when you are done, and always before
    copy-extras.sh --undo): backup gate, then in Finder copy
    extras-all/iPod/iOS/linux.bin into the iPod's iOS folder (Replace)
    and delete Apps/Data/TinyLLM/tllm110M-q4.bin from the iPod. Then
      sh /path/to/extras-all/copy-extras.sh --check
    should list the extras with every line ending in "same as the
    extras" (the line for iOS/linux.bin too). Eject.
