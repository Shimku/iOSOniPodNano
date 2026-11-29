# The 110M Tiny LLM, streamed from flash

The Chat tile's biggest model so far was the 42M (4-bit table): the whole
file has to fit in memory. This adds the 110M TinyStories model
(karpathy/tinyllamas `stories110M.bin`, MIT, 768 wide, 12 layers, 32000
tokens). It does not fit in the iPod's memory, so its layers are read
from the iPod's flash again for every word, through the read-only flash
driver (`/dev/nanda`, the FTL map the iOS app leaves), and nothing is
ever written. It has only run in NanoEmu so far; every speed figure for
the iPod below is an estimate.

Chat never picks it by itself. When it is on the iPod
(`Apps/Data/TinyLLM/tllm110M-q4.bin`), Chat still starts the 42M and adds
a line: "Also here: the 110M (4-bit) model ... To use it, type: big
model". Typing `big model` frees the 42M, reads the whole 110M file once
to check it, then shows the speed warning (how many MB each word reads,
and the estimated seconds per word, marked as an estimate). Answers from
it stop after 60 words. `small model` goes back to the 42M. From the
shell: `llm -S -m /mnt/ipod/Apps/Data/TinyLLM/tllm110M-q4.bin` (without
`-S`, `llm -m` still says "not enough memory" for a model that does not
fit whole, as before).

## What stays in memory, what is read each word

| Part | Size | Where |
|---|---|---|
| Embedding table (also the classifier), 4-bit | 13.2 MB | memory |
| Norms, RoPE table, tokenizer | 0.6 MB | memory |
| Work memory, with the key/value cache (256 positions, int16) | 9.5 MB | memory |
| Prompt buffer, one layer buffer | 4.0 MB | memory |
| Each of the 12 layers, every matrix 4-bit | 3.70 MB | flash, unless it fits in memory too |

`llm` uses the same rule as before (6 MB must stay free) and keeps as many
whole layers in memory as fit on top of the rest:

| Memory level (NanoEmu) | Free before Chat | Layers kept | Read per word |
|---|---|---|---|
| Bluetooth off | 46.4 MB | 3 of 12 | 32.6 MB |
| Bluetooth on, headphones playing | 37.8 MB | 1 of 12 | 39.8 MB |

Every layer is used exactly once per word, so no layer is "hotter" than
another: which ones stay does not matter, only how many (`llm` keeps the
first ones).

## The read pattern (measured in NanoEmu)

`llm -v` prints every read; `make llm110-test` saves them in
`read-pattern.txt`. For each word: one `pread` per streamed layer, in
layer order, 3,788,800 to 3,796,992 bytes each (the layer, widened to
whole 4 KB blocks), at increasing offsets 3.79 MB apart, then the same
again for the next word. The file is opened with `O_DIRECT`, so the
kernel reads straight into `llm`'s buffer and keeps nothing in its page
cache. The driver splits that into 16 KB flash pages: its counter
(`/sys/block/nanda/nand_stats`) went up by about 2,100 to 2,200 pages
per word with 3 layers kept (32.6 MB / 16 KB is 2,086). Opening the model
reads the whole 57.8 MB file once (the CRC check), in the same way.
`/proc/diskstats` shows no writes at all, and the flash image is
byte-for-byte unchanged after the test.

## Speed tricks, and what each one is worth

All measured in NanoEmu with `-icount shift=0` (one instruction per
nanosecond of guest time; `make llm110-speed`), with the `vfp` engine
the iPod would use, 6 words from the same prompt:

| Setting | MB read per word | Instructions per word | of which reading |
|---|---|---|---|
| 42M (4-bit table), whole in memory (for comparison) | 0 | 122 million | 0 |
| 110M, all 4-bit, 3 layers kept (the default, Bluetooth off) | 32.6 | 357 million | 32 million |
| 110M, all 4-bit, no layers kept | 43.4 | 370 million | 42 million |
| ... with the read-ahead thread (`-a`) | 44.0 | 370 million | 45 million |
| ... through the page cache, dropped after each read (`-b`) | 43.4 | 417 million | 81 million |
| 110M, int8 layers (4-bit table only), no layers kept | 81.4 | 400 million | 79 million |

- **4-bit weights for every layer** (`tools/q4all.py`, file version 3):
  halves what each word reads (81.4 to 43.4 MB with no layers kept) and
  shrinks the file from 99 MB to 59 MB. The cost in quality is small (see
  below). The int8 file only fits streamed with Bluetooth off.
- **Keeping layers in memory**: 3 layers kept saves a quarter of the
  reading (43.4 to 32.6 MB per word).
- **The prompt in one pass**: the prompt goes through one layer at a time
  for all its words (the engine's `pf_x`), so each layer is read once for
  the whole prompt, not once per prompt word. A 10-word beginning costs
  one pass instead of ten. Same results bit for bit.
- **`O_DIRECT`** instead of reading through the page cache: about half
  the instructions spent reading (no extra copy), and no cache to drop.
- **Read-ahead** (a second thread reads the next layer while this one is
  computed): no gain, so it is off. On the iPod it cannot help either:
  the flash driver waits for each page by polling, on the iPod's only
  CPU core, so reading and sums cannot overlap; and its second 3.7 MB
  buffer would cost one kept layer. It stays as `llm -a` for
  measurements.

About 325 million instructions per word are sums (3 per weight), the
rest is reading (about 1 million instructions per MB with `O_DIRECT`).

## Quality: perplexity on the computer

`make llm110-ppl` builds the same engine (`tllm.c` with all the patches)
for the computer as `tools/tllm_ppl.c` and scores the first 200 stories
of TinyStories' validation file (`TinyStories-valid.txt`, not used for
training; 38,015 tokens, each story cut at 255 tokens). Lower is better.

| Model file | Size | Perplexity | vs int8 |
|---|---|---|---|
| 110M int8 | 110.5 MB | 1.818 | |
| 110M 4-bit table | 99.0 MB | 1.827 | +0.5% |
| 110M all 4-bit (the one for the iPod) | 59.2 MB | 1.850 | +1.8% |
| 42M int8 | 42.4 MB | 2.019 | |
| 42M 4-bit table (Chat's model now) | 34.7 MB | 2.039 | +1.0% |
| 42M all 4-bit | 22.9 MB | 2.147 | +6.3% |
| 15M int8 | 15.8 MB | 2.367 | |

So the 110M in 4 bits is still clearly better than the 42M Chat uses
now. (The 42M in all 4 bits would fit in memory with room to spare, but
it loses more quality than the 110M does.) The same tool also checks
that the streamed engine gives the same words as the whole-file engine
(`tllm_ppl same`).

## Estimated speed on the iPod (not measured)

Time per word = the sums + the reading.

- **Sums**: about 325 million instructions per word. At 342 MHz and
  between 1 and 0.5 instructions per clock (the same assumption as the
  42M estimate in the main README): about 1.0 to 1.9 s.
- **Reading**: no read rate for the nano 7G's flash chip is published.
  The chip is a Toshiba THGBX2G7D2JLA01, 128 Gbit (iFixit's teardown);
  its datasheet is not public. So the rate is worked out from parts, per
  16 KB page, as Linux's driver reads them (one page at a time, waiting
  for each):
  - reading the page inside the chip: 50 to 130 microseconds (130 is the
    maximum in the datasheet of a similar 128 Gbit MLC chip, the
    H7A2DG21C1CX; this chip's own figure is not known);
  - moving 16 KB over the chip's 8-bit bus: 330 to 820 microseconds (20
    to 50 MB/s; a flash parts database, flash.itho.cn, lists this chip
    as asynchronous-mode, and 50 MB/s is that mode's top speed in the
    same datasheet);
  - the driver's two copies of the page: 160 microseconds to 1 ms (the
    only memory speed measured on a nano 7G is NanoApps' Probe app
    under iOS, memcpy at about 33 MB/s; Linux maps memory cached, so it
    may be several times faster);
  - the driver's own instructions: about 50 to 100 microseconds.

  That is 0.6 to 2.0 ms per page, about 8 to 27 MB/s. The only public
  read figure for the nano 7G itself, about 15 MB/s in disk mode over USB
  (one USBDeview result at usbspeed.nirsoft.net, which also includes iOS
  and USB), is inside that range. Reading 32.6 MB then takes about 1.2
  to 4.1 s.

| Memory level | Read per word | Estimate per word | Words per minute |
|---|---|---|---|
| Bluetooth off (3 layers kept) | 32.6 MB | about 2 to 6 s | about 10 to 27 |
| Bluetooth on (1 layer kept) | 39.8 MB | about 2.4 to 7 s | about 9 to 25 |

For comparison the 42M (4-bit table) estimate is 1.3 to 2.7 words per
second. The warning in Chat shows the same estimate. The real number is
the tokens/s line `llm` prints after each answer on the iPod; the line
under it says how much of each word was spent reading.

## Buttons under load (fixed in buttons.c)

In one NanoEmu run Chat closed itself during a long 110M answer. The
buttons driver's I2C waits are wall-clock timeouts; under the streaming
load one could run out mid-transfer and the PMU bytes came back shifted
(register 8's idle 0x02 in register 7's place), which reads as Home and
Power pressed; two in a row passed the debounce and Chat's terminal quit
on Home. `buttons.c` now drops samples whose non-button bits are off
their idle values (a value that persists for 0.5 s becomes the new idle,
so the buttons can never be locked out), logging `nano7-buttons: ignored
a garbled PMU read`. The ScummVM test logged 3 such samples (`02 00`).
`term` now logs why it ended and shows a crashed program's signal for
3 s before going home. `llm110-test` fails if Chat closes without Home.

## Files

- `initramfs/tllm-q4stream.patch`: the engine (Tiny LLM's `tllm.c`, MIT,
  fetched at build time): up to 12 layers; file version 3 (every matrix
  4-bit, the same form as the 4-bit table: per row a float scale, per 32
  values a byte multiplier, signed 4-bit values two per byte);
  `tllm_layer_span` and `tllm_open_stream` (layers fetched through a
  function); `pf_x` (the prompt one layer at a time); `score` (logits for
  prompt words, for the perplexity tool). Version 1 and 2 files give the
  same results bit for bit as before (checked: same checksums for the
  15M, 42M and 42M 4-bit table, greedy and sampled).
- `initramfs/llm.c`: streaming (`O_DIRECT` reads, the CRC check and the
  kept layers in one pass when opening, `-S -R -a -b -n -v`), `llm -l`
  shows whether a model fits streamed, Chat's `big model` and `small
  model`, the speed warning.
- `tools/q4all.py`: makes the version 3 file from `tllm110M.bin`
  (`mkmodel.py --seq 256`) or from a 4-bit-table file.
- `tools/tllm_ppl.c`: perplexity, and whole-versus-streamed checks, on
  the computer.
- `tests/llm110_emu.py`: the NanoEmu test (`make llm110-test`, about 6
  minutes; `make llm110-speed`, about 4 minutes).
