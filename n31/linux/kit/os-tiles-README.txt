OS tiles kit (os-tiles-3)

New since os-tiles-2
  - Chat has a second, chattier model, TinyTalk 2 (TheREZOR, CC BY-NC-SA
    4.0, non-commercial): small talk that remembers the conversation.
    It is the default in Chat; its model file (19.7 MB) is in this kit at
    Apps/Data/TinyTalk/TINYTALK2.BIN with a README.txt crediting it.
    Type "tiny model" for Tiny 2.1, "talk model" to come back, "new chat"
    to forget the conversation. In the emulator's Chat tile a short reply
    took about 30 s, its first words after about 8 s (emulator time, not
    measured on the iPod).
  - Chat shows your question once (it came twice before).
  - Android: a start-up race is fixed in the kernel (a service asking
    Android's service manager before it was ready got an error and never
    asked again; Android then stayed on a black screen). Seen in the
    emulator: once in 11 starts of 2.3, and in a start of 4.0.
  - Android's Home key: needs the images from the kit android-images-2
    (made on this Mac, copied after this kit), and works in 2.2, 2.3 and
    4.0. With the older images, and in 1.6, Home does nothing; Power
    (Back), Play (Menu) and Volume work.
  - Use this kit instead of os-tiles-2. If you already copied os-tiles-2,
    you can copy this one over it; its --undo then puts os-tiles-2 back.

What it does
  Your Home Screen gets three tiles next to iOS: Android, Sailfish and Chat.
  - Android: lists the Android images in the Android folder (Android 1.6,
    2.2, 2.3 ...) and starts the one you tap, straight into Android. With
    only one image it starts that one at once.
  - Sailfish: starts Sailfish/sailfish.sqfs straight away. Android's own
    start-up steps are skipped for it (new in os-tiles-3).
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
    sh ~/nano7-tests/os-tiles-3/mac/nano-usb-log.sh
  (it waits for the port; the log goes to ~/nano7-tests/usb-logs/; Ctrl-C
  stops). Take the usblog file away again afterwards.

  linux.bin also has the Android start diagnostics (status lines at the
  bottom of the screen while Android starts) and the 684 MHz switch for
  Android and Sailfish; the CPU line now shows the real clock. An empty
  file Android/noboost keeps 342 MHz (for Sailfish too).

Install (personal Mac, iPod in Disk Mode)
  source ~/nano7/env.sh
  cd ~/nano7/nano7kit-nabase
  ./start nabase backup                        (must end with NABASE_BACKUP_OK)
  sh ~/nano7-tests/os-tiles-3/copy-os-tiles.sh --check
  sh ~/nano7-tests/os-tiles-3/copy-os-tiles.sh  (last line OSTILES3_COPY_OK)
  diskutil eject /Volumes/IPOD

Take it off again
  sh ~/nano7-tests/os-tiles-3/copy-os-tiles.sh --undo   (OSTILES3_UNDO_OK)
  puts back exactly the files that were there before (saved in
  ~/nano7-tests/ipod-originals/os-tiles-3/).

What to check on the iPod
  1. Home Screen: three new round icons (green robot, blue fish, purple
     chat bubble), the same size as the others.
  2. iOS app: the list shows iOS versions, no Linux row.
  3. Android tile: the list of your images; tap one. The status lines show
     "Android 1.6 starting ... CPU ... MHz"; it should not show the Linux
     home first. Photos at about 10 s, 30 s, 1, 2 and 3 minutes help.
     First try with an empty file Android/noboost (342 MHz: one thing
     changed at a time), then again without it (684 MHz).
  4. Sailfish tile: Sailfish starts (if Sailfish/sailfish.sqfs is there;
     the real Jolla one comes with the kit sfos-real-extra-2, copied
     after this one). The status lines at the bottom say "Sailfish OS
     1.1.6 starting" and go away a minute after its home screen is up.
  5. Chat tile: the chatbot, full screen; the first lines should say
     "TinyTalk 2 ready". Type what sound does a dog make, then enter, and
     note how long the answer takes (a photo of the timing line in
     [brackets]). Then ask something else (and a cat): the token count
     in that line goes up, it keeps the first question.
  6. Hold Home 2 s in each: back to the iPod.
