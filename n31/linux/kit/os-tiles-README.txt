OS tiles kit (os-tiles-4)

New since os-tiles-3 (after the first iPod test, 2 Dec)
  - Chat starts again on an iPod that still has the Linux kit's story
    models (Apps/Data/TinyLLM/tllm42M-4bit.bin). os-tiles-3 measured the
    free memory before loading TinyTalk 2 and then loaded the 42M story
    model as well: Linux stopped Chat for lack of memory ("llm stopped
    (signal 9)") and Chat started again, the same way, over and over. A
    story model is now loaded only when you type "story model", and only
    if it fits then (next to TinyTalk 2 the 42M does not; the small
    built-in one is used). Reproduced and checked in the emulator with the
    same 42M file.
  - Leaving Chat: the red back key and a short Home press go back to the
    iPod (they did nothing before). Hold Home 2 s still works.
  - The CPU stays at 342 MHz unless you ask for 684 MHz with an empty file
    named boost684 in the iPod's Android folder (for Sailfish too). On the
    first iPod test both 684 MHz starts froze (Android 1.6 on a black
    screen, hold Home did nothing; Nemo after a few minutes). It is not
    known yet whether the 684 MHz switch is why; 342 MHz is the clock the
    iPod's own software leaves, which Linux ran at before the switch came
    in (1 Dec). An Android/noboost file still keeps 342 MHz.
  - Status lines: for an image that never says it is up (the older Nemo
    Sailfish image) they go away after 60 s; over Nemo they flickered at
    the bottom of the screen. Android and the real Sailfish keep them
    until a minute after their home screen, at most 20 minutes, and they
    are always taken away at the end (before, after 20 minutes the last
    lines stayed).
  - Hold Home and the screen refresh have their own kernel work queues, so
    they keep running when memory is very short (they shared the kernel's
    common queue). Checked in the emulator that they still work; whether
    this was why Home did nothing on the black Android screen is not known.
  - Use this kit instead of os-tiles-3, and the kits that come with it
    (android-images-3, sfos-real-extra-3), which expect this linux.bin.
    Copy it over os-tiles-3; its --undo then puts os-tiles-3 back.

Earlier (os-tiles-3)
  - Chat's TinyTalk 2 (TheREZOR, CC BY-NC-SA 4.0, non-commercial): small
    talk that remembers the conversation, the default in Chat; its file
    (19.7 MB) is in this kit at Apps/Data/TinyTalk/TINYTALK2.BIN with a
    README.txt crediting it. "tiny model": Tiny 2.1, "talk model": back,
    "new chat": forget the conversation. In the emulator a short reply
    took about 30 s, its first words after about 8 s (emulator time).
  - Android: a start-up race fixed in the kernel (seen in the emulator
    once in 11 starts of 2.3, and in a start of 4.0).
  - Android's Home key works in 2.2, 2.3 and 4.0 with the images from
    android-images-3 (not in 1.6, not with older images).

What it does
  Your Home Screen gets three tiles next to iOS: Android, Sailfish and Chat.
  - Android: lists the Android images in the Android folder (Android 1.6,
    2.2, 2.3 ...) and starts the one you tap, straight into Android. With
    only one image it starts that one at once.
  - Sailfish: starts Sailfish/sailfish.sqfs straight away. Android's own
    start-up steps are skipped for it.
  - Chat: the chatbot, full screen (TinyTalk 2, or Tiny 2.1 without its
    file).
  The iOS app no longer lists Linux: each OS has its own tile. Linux is
  only the engine underneath (as on every Android phone); its home screen,
  games, paint and music are gone from this linux.bin. The first tiles
  kit's Linux tile is taken away.
  Back to the iPod from any of them: hold Home for 2 seconds.

  What to start reaches Linux in memory. Nothing is written to the iPod's
  disk when you tap a tile (the first tiles kit wrote iOS/.boot-once just
  before handing over, which never reached the disk, so Android opened the
  Linux home; this kit takes that file away).

  USB log (for finding out why something does not start): put an empty file
  named usblog in the iPod's iOS folder (touch /Volumes/IPOD/iOS/usblog),
  then the kernel's and Android's log goes to the Mac over the dock cable
  at every start. To save it on the Mac, before tapping the tile, with the
  iPod on the dock cable:
    sh ~/nano7-tests/os-tiles-4/mac/nano-usb-log.sh
  (it waits for the port; the log goes to ~/nano7-tests/usb-logs/; Ctrl-C
  stops). Take the usblog file away again afterwards.

  linux.bin also has the start diagnostics: status lines at the bottom of
  the screen while Android or Sailfish starts (time, CPU clock, free
  memory, swap, flash read, the last log line).

Install (personal Mac, iPod in Disk Mode)
  source ~/nano7/env.sh
  cd ~/nano7/nano7kit-nabase
  ./start nabase backup                        (must end with NABASE_BACKUP_OK)
  sh ~/nano7-tests/os-tiles-4/copy-os-tiles.sh --check
  sh ~/nano7-tests/os-tiles-4/copy-os-tiles.sh  (last line OSTILES4_COPY_OK)
  diskutil eject /Volumes/IPOD

Take it off again
  sh ~/nano7-tests/os-tiles-4/copy-os-tiles.sh --undo   (OSTILES4_UNDO_OK)
  puts back exactly the files that were there before (saved in
  ~/nano7-tests/ipod-originals/os-tiles-4/).

What to check on the iPod
  1. Chat tile: the first lines say "TinyTalk 2 ready" (no "signal 9").
     Type what sound does a dog make, then enter: a photo of the answer
     and its timing line in [brackets]. Then and a cat: the token count in
     that line goes up. Then tap the red back key: back to the iPod.
  2. Sailfish tile (with the older Nemo image still there): the status
     lines at the bottom go away about a minute after the start; does the
     screen still flicker, does it freeze? Photos at 30 s, 1, 2, 5 min.
  3. Android tile, 1.6 (342 MHz now): photos at 10 s, 30 s, 1, 2, 3 and 5
     minutes. Is there small text at the bottom (the status lines) while
     the screen is black? It is slow at 342 MHz: give it 5 minutes. Play
     (Menu), Power (Back), Volume. Hold Home 2 s to leave.
  4. Only after 3: the same with an empty file Android/boost684 (684 MHz),
     to compare. Take the file away afterwards.
  If something freezes or stays black: the USB log above, then send the
  file from ~/nano7-tests/usb-logs/.
  Hold Home 2 s in each: back to the iPod.
