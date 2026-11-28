# nanort: full-memory mode for our own apps

nanort is a small bare-metal runtime for the iPod nano 7G. It is packed into
the same XBOT bundle format as `xnu_ios.bin` and started by the same xboot
stub, so it boots the way iOS does, but instead of a kernel the whole 64 MiB
of DRAM is left to one app (about 61 MiB of heap).

What it has:
- the display: two 240x432 32-bit frame buffers, presented with the LCD
  window + MIPI-DSI sequence the iOS kernel uses on real hardware
  (`xnu/pexpert/arm/pe_s5l8740_n31.c`)
- touch: the kernel's own SPI2 touch transport (`n31_touch_transport.c`),
  compiled unchanged
- a flat MMU map with caches and VFP on, a microsecond clock, UART logging,
  a heap, and read-only files packed into the bundle
- a test pattern app (`demo.c`): colour bars, gradients, a moving box, live
  heap and frame-rate numbers, and a trail where the screen is touched

## Build and run in NanoEmu

```
make -C n31/nanort          # build/nanort/nanort-demo.bin
make -C n31/nanort run      # boots it in NanoEmu (build NanoEmu first)
```

Files can be packed in with `pack.py IMAGE OUT --file /path=host_file`; apps
get them with `nr_file()`. They are not copied at boot: the file table points
into the loaded bundle.

## Running a nano7kit app: Tiny LLM

`hb/` is a small stand-in for the NanoApps SDK (raw surface, touch, files,
heap, font, time), enough for an unchanged nano7kit app to link against
nanort. Tiny LLM is the first one:

```
make -C n31/nanort tinyllm MODEL=15M       # or 42M, or 260K
make -C n31/nanort run-tinyllm MODEL=15M
```

The app's sources are downloaded at build time from github.com/Shimku/nano7kit
at a pinned commit (MIT). `tinyllm-model.sh` downloads the TinyStories
checkpoint (karpathy/tinyllamas) and converts it with nano7kit's
`mkmodel.py`; set `TLLM_CACHE` to a folder that already has the downloads to
skip them. No model files are kept in this repository.

The model stays where the bundle put it; only the working memory is
allocated. Measured in NanoEmu (emulator speed, not iPod speed):

| Model | File | Working memory | Heap left | Speed in NanoEmu |
|---|---|---|---|---|
| stories15M | 15.8 MB | 2.3 MB | 44 MB | 26.2 tokens/s |
| stories42M | 42.4 MB | 4.7 MB | 16 MB | 9.8 tokens/s |

For comparison, the 260K model is what fits inside a normal NanoApps app.

Status: tested in NanoEmu only. It has not been run on an iPod, and nothing
here writes to flash: nanort has no NAND or USB driver at all.

The 8x8 font is Daniel Hepper's public-domain `font8x8_basic.h`
(github.com/dhepper/font8x8).
