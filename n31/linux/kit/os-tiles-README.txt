OS tiles kit (os-tiles-12)

New since os-tiles-11 (5 Dec, after the ninth iPod test)
  - The "freezes": Android 1.6, 2.3 and 4.0 and Sailfish stopped reacting
    after a few minutes left alone, and 4.0 showed a lock screen that could
    not be unlocked. Most likely that is Android (and Sailfish) going to sleep after a
    minute without a touch: this iPod has no backlight for them to switch
    off, so the last picture stays on the screen, touches are dropped, and
    a button wakes Android into its lock screen. The setting that keeps the
    screen on ("Stay awake while charging"; Sailfish: never blank) was set
    once, early, by a slow Android helper (svc) given 60 s, and on Sailfish
    4 s after its display service started: enough in the emulator, not on
    the slower iPod, most likely. Now both are tried again and again until
    the setting reads back as on (Android: from the moment its power
    service answers, each try given 120 s, for up to 20 minutes; Sailfish:
    every 5 s for up to 5 minutes), and the kernel log says when it took
    ("stay awake while charging: on", "display never blanks").
  - Home: no more starts where Home does nothing at all. Android ignores
    Home until its lock screen believes the device is set up, and a timing
    race at every start could leave it believing "not set up" (seen about
    1 start in 6 in the emulator, again on 5 Dec). Running Google's setup
    app once more (since os-tiles-10) could not fix that, it turned out:
    Android skips writing a setting that already has that value, so the
    lock screen was never told. The images (android-images-6) now make that
    check answer "set up" outright, and the re-run is gone (two fewer slow
    helper programs right after the start).
  - Android 4.0 and 4.2: no lock screen at all (android-images-6), so if
    they ever do sleep, a button brings the screen back as it was. In
    os-tiles-11's 4.0 the lock screen should open with Play (Menu); the
    emulator was not tried.
  Emulator: os-tiles-11 never slept there (the setting took in time), so
  the emulator cannot show the fix; what it shows is that the setting is
  on after the start, that Android keeps working, and the log lines.

Earlier (os-tiles-11, 5 Dec, after the eighth iPod test)
  - A Linux tile: a Linux shell on the iPod's screen, with the same
    keyboard as Chat. It starts with a few lines about the iPod (Linux
    version, CPU clock, memory); then any busybox command (ls, top, free,
    vi, dmesg...). The iPod's files are in /mnt/ipod (read-only); llm
    starts Chat. The red back key or Home leaves (the iPod restarts).
    Emulator: the hello is drawn, "ls /mnt/ipod" typed on the keyboard
    lists the iPod's folders, "exit" leaves.
  - Android: your own apps. Every .apk file in the iPod's Android/apps
    folder (put there in Finder) is one of Android's apps from the next
    start on; delete the file and it is gone. Android/hide.txt hides
    built-in apps (one name a line: Browser, Calculator, Clock,
    Keyboard...). Details in android-images-5's README. Emulator, all five
    releases: two apps from the folder (one with a space in its name)
    installed and Frozen Bubble opened and played from it, the Mac's "._"
    files skipped, Calculator hidden, Settings refused (Android needs it).
  - Screenshots over the dock cable: with the USB serial console on
    (iOS/usblog), sh mac/nano-shot.sh on the Mac saves what is on the
    iPod's screen as a PNG (Android, Sailfish, Chat, Linux). The emulator
    has no USB, so this is tested on this Mac against a pretend iPod on a
    pseudo terminal (the real iPod-side script, a made-up screen): the PNG
    has exactly the screen's pixels. Not tried on an iPod yet.
  - Android 4.0's home screen: no black strip down the left any more. The
    wallpaper service is told the launcher's wallpaper size (480 x 432)
    before it starts, instead of finding it out after it has made the
    picture. Emulator: the strip is gone.
  - The Linux tile comes with this kit now (os-tiles-2 to 10 took the first
    tiles kit's Linux tile away; the copy saves it first, and --undo puts
    it back).
  Measured in the emulator only, apart from what the last test showed.

Earlier (os-tiles-10, 4 Dec, after the seventh iPod test, where Android
1.6, 2.2, 2.3 and 4.0 and Sailfish all ran on the iPod for the first time)
  - Home on Android: Android ignores Home until a flag says the device is
    set up, which the SDK's setup app (SdkSetup) writes at every start
    (here every start is a first start: Android's data is in RAM). 1.6's
    image had no SdkSetup (android-images-4 puts it back), and on 1.6 and
    2.2 a timing race in Android itself sometimes made the lock screen
    miss the flag, so Home did nothing until the next start. This kernel
    runs SdkSetup once more 20 s after Android has started. Emulator: it
    ran in every start of 1.6, 2.2, 2.3 and 4.0; Home worked in the last
    3 starts of 1.6, 2.2 and 2.3 each (4.0: in its one start with the final image; an earlier one ran while the Mac slept).
  - Android 1.6's wallpaper fills the screen: its default picture now goes
    in as the wallpaper file (drawn at its own size), as when you picked
    one from the list; before it was scaled down, with dark bars.
  - Background apps are closed when memory runs low, as Android expects:
    Android's own low memory killer (removed from Linux in 2017) is back,
    with levels for this iPod, and Android may now set each app's
    priority (before, every app kept the start-up value, and with many
    apps open the kernel took a random small program instead). Emulator,
    with ten apps opened one after another: 1.6, 2.2 and 2.3 opened all of
    them, 7 to 31 background apps closed, nothing else killed.
  - The date: the clock now comes from the iPod's own clock chip (read as
    the iOS port does), so Android and Sailfish show today, not 1970.
  - The yellow status lines go away 15 s after the home screen is up (60 s
    before; on 1.6 they covered the bottom for a minute).
  - Android 4.2 and up get their data in their own RAM disk (4.2.2 needs
    it to start; android-images-4 can make a 4.2.2 image).
  - Chat (TinyTalk 2):
    - "selftest": checks the model in memory against its check numbers
      from loading (and names any part that changed), does the same sum
      three times (must be identical, and the same as in the emulator) and
      the likeliest answer (a computer says "A dog says woof!"). Ends with
      SELFTEST OK or SELFTEST FAILED. On the iPod (seventh test) Chat's
      answers were muddled, while the same program and file answer well
      on a computer and in the emulator; this tells which part differs.
    - Before every answer it checks the model in memory; if any part
      changed, it reads it again and says so in [brackets]. The model is
      locked in RAM (never swapped out).
    - Faster sums: whole-number maths with the Cortex-A5's SMLAD (two
      multiply-adds at once); the same answers as before on a computer,
      1.8 times fewer instructions in the emulator. "float maths" goes back
      to the old way, "fast maths" to the new.
    - The answer line shows tokens a second. "examples" lists six things
      to say; type a number to send one.
    - The first answer is always the same for the same first message (a
      fixed random seed): in the emulator, "what sound does a dog make"
      gets "Woof, woof! That is what a dog says."
  - Sailfish: llvmpipe, the faster renderer, is the default now (an empty
    file Sailfish/softpipe goes back); see sfos-real-extra-7.
  Corrections to os-tiles-9 below: 1.6's Home was not "SdkSetup stops 1.6"
  (those emulator runs were made while the Mac slept); 2.2's Home was the
  race above, not its launcher.
  Measured in the emulator only.

Earlier (os-tiles-9, 3 Dec night)
  - Memory compaction is on. Every program that starts needs one 16 KB
    piece of memory in one piece (its page table); after a while the
    memory is cut up into small pieces, and this kernel could not move
    them together, so it killed the biggest program instead, with 19 MB
    still free: in the emulator lipstick (Sailfish's home screen) was
    killed that way while a program started ("order=2 ... COMPACTION is
    disabled!!!", 3 Dec). That may be the glitch when Sailfish opened a
    second app on the iPod. Android starts programs all the time too.
    With this kernel: 7 Sailfish starts and 10 Android starts in the
    emulator, no program killed. In a Sailfish start with Settings open,
    the kernel's background compactor woke 7 times by itself and 652
    pages were moved, so there were always free blocks of 4 pages (16 KB)
    and more; no program ever had to wait for it.
  - The USB serial log (an empty file iOS/usblog): the USB controller's
    FIFO memory is now split the way freemyipod's Linux splits it on this
    iPod (they run a USB network link on it): every sending FIFO holds a
    whole 512-byte USB packet. The split before (the iOS driver's) can
    give each sending FIFO less than one packet; Linux's dwc2 driver then
    refuses the serial port's data endpoint ("No suitable fifo found"),
    which would explain the port that appeared on the Mac but sent 0
    bytes. Not checked on an iPod yet. The kernel log says which split
    it used ("s5l8740 FIFOs: ...").
  - Chat's "kernel" shows the lines that matter most first: a panic or
    lockup, then the USB lines (the FIFO split, any dwc2 error), then the
    others, 6 at most.
  - With sfos-real-extra-6, Sailfish's faster renderer (an empty file
    Sailfish/llvmpipe) works in the emulator; see its README.
  - Still open: Android 1.6's Home key does nothing (Back, Menu and Volume
    work). 1.6 only takes Home once the device counts as set up, and its
    lock screen reads that once at start; the SDK's setup app that sets it
    stops 1.6 from reaching its home screen (emulator, 3 of 3 starts).
  - Also open: on Android 2.2, Home sometimes leaves the app list open
    (emulator, 2 of 6 runs; a second Home did nothing either). The kernel
    sends the key and Android takes it; 2.2's own launcher keeps the list.
    Hold Home 2 s to leave as usual. 1.6's Volume panel shows (the
    emulator check missed it before: it is small and see-through).
  Measured in the emulator only.

Earlier (os-tiles-8, after the fifth iPod test, 3 Dec)
  - Why Android was black on the iPod: the screen's pixels are 32 bits,
    the top 8 bits are transparency, and the iPod's display controller
    uses them. Everything the kernel drew (Android's whole picture, which
    the kernel converts from 16 to 32 bits, and the status lines) had
    transparency 0, which the iPod shows as black. Apps that draw for
    themselves (Chat, Sailfish) write 0xff and showed. Chat's screen test
    found it: the stripes showed, the status lines were a black bar. Now
    every pixel the kernel writes is opaque.
  - Android 4.0 drew its own 32-bit pixels, also with transparency 0 (on
    the iPod it would have stayed black too); it now goes through the
    same 16-bit conversion as every other release.
  - The emulator ignored those 8 bits, so every test passed there; it now
    shows transparent pixels black, as the iPod did. With it, os-tiles-7
    shows exactly what the iPod showed (Android black while it runs, the
    status lines black); os-tiles-8 passes.
  - Why Android 1.6 never started on the iPod (found with Android/console
    in the fifth test): Dalvik, which runs every Android app, died again
    and again with "signal 4 (SIGILL)" at libdvm.so +0x12298. That is the
    instruction "ldrd r0, r1, [r3, r1]" (a 64-bit load whose offset
    register is also loaded into), which older ARM chips ran and the
    iPod's Cortex-A5 refuses. The kernel now does it for the program
    (armv5_ldrd, only that one case); the kernel log says so once, with
    "armv5_ldrd: ... emulated". The emulator refuses it now too, as the
    iPod did: with it, os-tiles-7 crashes exactly as the iPod showed
    (same address), and os-tiles-8 reaches Android 1.6's home screen.
    Android 2.2 needs it too (its Dalvik has the instruction elsewhere);
    2.3 and 4.0 do not.
  - Chat's screen test now takes its status lines away at the end (they
    stayed as a black bar over the keyboard: an empty write to the kernel
    is ignored, so it now writes a line break).
  - Android/console only changes Android starts now (it also drew the
    console over Sailfish). With it, Android draws straight into the
    32-bit screen, so its own picture stays black (transparency 0); the
    console text still shows. It is for reading the log lines only.
  Measured in the emulator only.

Earlier (os-tiles-7, after the fourth iPod test, 3 Dec)
  - On the iPod the status lines at the bottom of the screen have never
    appeared, not even before Android starts (the bars seen at the start
    are the iPod's own loading bar). In the emulator they always do. Two
    tools to find out why, and why Android stays black:
    - Chat: type screen test. Nine coloured stripes fill the screen,
      numbered 1 to 9 with their first row (0, 48, ... 384), a white line
      on the first and last row, and five status lines at the bottom
      ("STATUS LINE 1 (yellow)" to 5). A photo shows which parts of the
      picture reach the screen. Any button ends it.
    - Chat: type kernel. First, marked *, the lines that say how the
      screen, the flash and the CPU started (whether the screen driver
      that draws the status lines started at all), then the kernel's
      last messages.
    - An empty file named console in the iPod's Android folder keeps the
      kernel's text on the screen while Android starts, Android's own log
      lines included, instead of the black screen. Photos of the last
      lines show where Android stops.
  - 684 MHz is the default again (iOS on this iPod runs at 684 MHz
    always). Every 684 MHz start since os-tiles-5 ran without a freeze on
    the iPod; the freezes before had a flash-driver bug behind them that
    os-tiles-5 fixed. An empty file Android/noboost keeps 342 MHz;
    Android/boost684 is no longer needed (it does no harm).
  - Chat's help says in plain words what each command does.
  - Stage 1 can pass a renderer choice to Sailfish (an empty file
    softpipe or llvmpipe in the iPod's Sailfish folder). Only softpipe
    works so far: llvmpipe stops when an app opens (see sfos-real-extra-5),
    so don't make that file.
  Measured in the emulator only.

Earlier (os-tiles-6, after the third iPod test, 3 Dec)
  - Android went to black pixels on the iPod with no status lines, while
    hold Home still worked. The status lines and the screen refresh can no
    longer be held up by a busy Android (they run at the same high
    priority as the Home check), and a new line shows the two programs that
    used the most CPU in the last 3 seconds ("top: ..."). A photo of the
    black screen now says what Android is doing.
  - An empty file named nosound in the iPod's Android folder starts Android
    without its sound (to see whether the sound path is what blocks it).
  - Chat: one line at the top (model, credit, back key); "help" lists the
    rest.
  Measured in the emulator only; the iPod's results are what this kit is for.

Earlier (os-tiles-5, after the second iPod test, 2-3 Dec)
  - Chat is several times faster. TinyTalk 2 did all its arithmetic in
    software (the program was built for a CPU without floating point), so
    on the iPod a short reply took 75 s, its first letter 33 s. It now
    uses the iPod's floating-point unit (VFP), with the same results: the
    emulator counts 1,600 million instructions for that reply instead of
    24,500 million (the old count, at 342 MHz, predicted the iPod's 75 s
    well). How fast it is on the iPod is not measured yet; one
    instruction a cycle would be 5 s, floating point is slower than that.
    That it repeats itself ("a dog says woof" for "and a cat") is the
    model: it is very small.
  - Freezes: on the iPod the screen froze and holding Home did nothing,
    three times (Android 1.6, and Nemo at 684 MHz and again at 342 MHz).
    Two changes, neither shown yet to be the cause:
    - The flash driver's waits had no working time limit: a status bit
      that never came kept the CPU in that wait for hours, and with one
      CPU and no preemption in this kernel nothing else ran (no screen
      refresh, no hold-Home check). They now give up after 100 ms, the
      read fails, and the kernel log says "nanda: FMC ... no bit".
    - If the kernel ever loops in one place for 20 s, it now stops
      ("soft lockup"), shows why on the screen as yellow and white lines at
      the bottom ("STOPPED: ...", the lockup line, where the CPU was) and
      restarts the iPod 10 s later. Take a photo of those lines.
    Checked in the emulator: the lockup restart is armed, reading the
    20 MB Chat model hit no flash time limit, and a crash made on purpose
    showed STOPPED on the screen, then restarted.

Earlier (os-tiles-4, after the first iPod test, 2 Dec)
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
  Your Home Screen gets four tiles next to iOS: Android, Sailfish, Chat and
  Linux.
  - Android: lists the Android images in the Android folder (Android 1.6,
    2.2, 2.3 ...) and starts the one you tap, straight into Android. With
    only one image it starts that one at once. Your own apps: .apk files in
    the iPod's Android/apps folder (android-images-5's README).
  - Sailfish: starts Sailfish/sailfish.sqfs straight away. Android's own
    start-up steps are skipped for it.
  - Chat: the chatbot, full screen (TinyTalk 2, or Tiny 2.1 without its
    file).
  - Linux: a Linux shell on the screen with an on-screen keyboard
    (busybox: ls, top, free, vi, dmesg...); the iPod's files are in
    /mnt/ipod, read-only; llm starts Chat from there. The red back key or
    Home leaves.
  The iOS app no longer lists Linux: each OS has its own tile. Back to the
  iPod from any of them: hold Home for 2 seconds.

  What to start reaches Linux in memory. Nothing is written to the iPod's
  disk when you tap a tile (the first tiles kit wrote iOS/.boot-once just
  before handing over, which never reached the disk, so Android opened the
  Linux home; this kit takes that file away).

  USB log and screenshots, over the dock cable: put an empty file named
  usblog in the iPod's iOS folder (touch /Volumes/IPOD/iOS/usblog). Start a
  tile, then plug the cable in (a plugged-in iPod shows "Connected" and
  starts no tile). On the Mac:
    sh ~/nano7-tests/os-tiles-11/mac/nano-usb-log.sh
  saves the kernel's and Android's log in ~/nano7-tests/usb-logs/ (Ctrl-C
  stops), and
    sh ~/nano7-tests/os-tiles-11/mac/nano-shot.sh
  saves what is on the iPod's screen as a PNG in ~/nano7-tests/shots/
  (add --sideways for Chat and Linux, which are drawn sideways). One at a
  time on the cable: stop the log first. Take the usblog file away again
  afterwards.

  linux.bin also has the start diagnostics: status lines at the bottom of
  the screen while Android or Sailfish starts (time, CPU clock, free
  memory, swap, flash read, the last log line).

Install (personal Mac, iPod in Disk Mode)
  source ~/nano7/env.sh
  cd ~/nano7/nano7kit-nabase
  ./start nabase backup                        (must end with NABASE_BACKUP_OK)
  sh ~/nano7-tests/os-tiles-11/copy-os-tiles.sh --check
  sh ~/nano7-tests/os-tiles-11/copy-os-tiles.sh  (last line OSTILES11_COPY_OK)
  diskutil eject /Volumes/IPOD

Take it off again
  sh ~/nano7-tests/os-tiles-11/copy-os-tiles.sh --undo   (OSTILES11_UNDO_OK)
  puts back exactly the files that were there before (saved in
  ~/nano7-tests/ipod-originals/os-tiles-11/).

If the screen freezes: wait 30 s. If yellow and white lines appear at the
bottom ("STOPPED: ..."), photograph them before the iPod restarts by itself
(10 s). If nothing appears and Home does nothing: hold Sleep/Wake and Home
until the screen goes off (about 8 s), and say so.
