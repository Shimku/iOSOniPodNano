TINYTALK2.BIN: the TinyTalk 2 model for the Chat tile

Model: TinyTalk 2 by TheREZOR
  https://huggingface.co/TheREZOR/TinyTalk-2
  (commit 2b55040281013975a4d97e3db8d634f78b31c6b1)
Licence: Creative Commons Attribution-NonCommercial-ShareAlike 4.0
  https://creativecommons.org/licenses/by-nc-sa/4.0/
  Non-commercial use only. This file is shared under the same licence.
Credits from the model card: base model roneneldan/TinyStories-Instruct-8M
  (Eldan and Li, TinyStories, arXiv:2305.07759); trained on SODA (Kim et
  al., arXiv:2212.10465), TinyStoriesInstruct, DailyDialog (Li et al.,
  arXiv:1710.03957) and SciQ question texts (Welbl et al., arXiv:1707.06209).

Changed from the original: the weights were converted to the TTK2 format
used on the iPod (each weight row rounded to 8-bit numbers with one scale
per row; the other numbers kept as 32-bit floats; a CRC32 at the end).
The model's architecture, vocabulary and training are TheREZOR's,
unchanged. The conversion is tools/tinytalk2.py in Shimku/iOSOniPodNano
(n31/linux):
  python3 tools/tinytalk2.py fetch DIR
  python3 tools/tinytalk2.py convert DIR TINYTALK2.BIN

The Chat tile uses this file when it is here (Apps/Data/TinyTalk/) and
fits in memory; without it, Chat uses Tiny 2.1.
