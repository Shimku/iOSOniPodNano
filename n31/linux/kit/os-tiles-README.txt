OS tiles kit (os-tiles-2)

What it does
  Your Home Screen gets three tiles next to iOS: Android, Sailfish and Chat.
  - Android: lists the Android images in the Android folder (Android 1.6,
    2.2, 2.3 ...) and starts the one you tap, straight into Android. With
    only one image it starts that one at once.
  - Sailfish: starts Sailfish/sailfish.sqfs straight away.
  - Chat: the chatbot (Tiny 2.1), full screen.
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
  at every start.

  linux.bin also has the Android start diagnostics (status lines at the
  bottom of the screen while Android starts) and the 684 MHz switch for
  Android; the CPU line now shows the real clock. An empty file
  Android/noboost keeps 342 MHz.

Install (personal Mac, iPod in Disk Mode)
  source ~/nano7/env.sh
  cd ~/nano7/nano7kit-nabase
  ./start nabase backup                        (must end with NABASE_BACKUP_OK)
  sh ~/nano7-tests/os-tiles-2/copy-os-tiles.sh --check
  sh ~/nano7-tests/os-tiles-2/copy-os-tiles.sh  (last line OSTILES2_COPY_OK)
  diskutil eject /Volumes/IPOD

Take it off again
  sh ~/nano7-tests/os-tiles-2/copy-os-tiles.sh --undo   (OSTILES2_UNDO_OK)
  puts back exactly the files that were there before (saved in
  ~/nano7-tests/ipod-originals/os-tiles-2/).

What to check on the iPod
  1. Home Screen: three new round icons (green robot, blue fish, purple
     chat bubble), the same size as the others.
  2. iOS app: the list shows iOS versions, no Linux row.
  3. Android tile: the list of your images; tap one. The status lines show
     "Android 1.6 starting ... CPU ... MHz"; it should not show the Linux
     home first. Photos at about 10 s, 30 s, 1, 2 and 3 minutes help.
     First try with an empty file Android/noboost (342 MHz: one thing
     changed at a time), then again without it (684 MHz).
  4. Sailfish tile: Sailfish starts (if Sailfish/sailfish.sqfs is there).
  5. Chat tile: the chatbot, full screen.
  6. Hold Home 2 s in each: back to the iPod.
