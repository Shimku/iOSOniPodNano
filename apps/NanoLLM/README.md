# NanoLLM

A small on-device story writer for iOS 3 running on the iPod nano 7th generation
(via iOSOniPodNano). It is a native UIKit app that runs TinyStories language
models entirely on the nano. There is no network and no server.

| Start | Writing (15M) | 42M | 260K |
|---|---|---|---|
| ![](screenshots/start-ios3-nanoemu.png) | ![](screenshots/writing-ios3-nanoemu.png) | ![](screenshots/ios3-nanoemu-42m.png) | ![](screenshots/ios3-nanoemu-260k.png) |

All screenshots are from iOS 3.1.3 in NanoEmu, not from real hardware.

## Models

| Model | File (int8) | Working RAM | NanoEmu speed |
|---|---|---|---|
| stories260K | 0.5 MB | about 0.7 MB | about 60 tok/s |
| stories15M | 17 MB | about 3 MB heap + weights paged from disk | 4.5 to 4.8 tok/s |
| stories42M | 47 MB | about 5.5 MB heap + weights paged from disk | about 0.2 tok/s |

Weights are memory-mapped, so iOS can drop and re-read them instead of killing
the app. 42M does not fit in the RAM left over by iOS 3, so it works but spends
most of its time paging weights back in. 15M is the default and the practical pick.

NanoEmu runs unthrottled, so speeds above depend on the host computer and are not
a prediction for the real nano.

Rough estimate for real hardware: the inner loop does 4 int8 multiply-adds in
about 2.6 ARMv6 instructions per multiply-add (SXTB16 + SMLAD, unrolled), and
stories15M needs about 15 million multiply-adds per token, so roughly 50 million
instructions per token. At the nano's few-hundred-MHz clock that is about 2 to 4
tokens per second for 15M if its weights stay in RAM, and much less if iOS has to
page them back in from flash. 260K should feel instant. 42M will be very slow.

The model picker is locked while a story is being written; tap Stop first.

## Building (Linux or macOS, no iPhone SDK)

You need clang (tested with 19), Python 3 with numpy, and `ld64`, `nm`,
`install_name_tool` and `strip` from cctools-port (the same pin iOSOniPodNano uses).

```sh
./tools/fetch_models.sh          # downloads and quantizes the models into models/ (not committed)
make CCT=/path/to/cctools/bin app  # produces out/NanoLLM.app
make host-test                     # optional: runs the engine on your computer
```

How it builds without an SDK:

- `src/crt1.S` is a tiny program entry point.
- `tools/mkstubs.py` generates stub libSystem, libobjc, Foundation, UIKit and
  CoreGraphics dylibs from the symbols the objects actually import.
- `src/objc_c.h` calls the Objective-C runtime from plain C; `src/app.c` defines
  the app delegate class at runtime.
- `src/rt.c` carries the integer division helpers iOS 3.1 libSystem does not export.
- The bundle ID is `com.n31.nanollm`, so iOSOniPodNano's UI scaler shows it at the
  nano's native 240x432 instead of a clipped scaled iPhone layout.

## Installing

Copy `out/NanoLLM.app` into `/Applications` of the iOS image (`/iOS/iOS 3.img`
on the iPod disk) while iOS is not running, then boot iOS. On a Mac the image can
be attached with `hdiutil attach`. Code signing is off on this port, so the app
does not need to be signed.

## Credits

- Inference code is adapted from [llama2.c](https://github.com/karpathy/llama2.c)
  `runq.c` by Andrej Karpathy (MIT).
- Models: [karpathy/tinyllamas](https://huggingface.co/karpathy/tinyllamas)
  (MIT), trained on TinyStories. They are downloaded at build time, not stored here.
