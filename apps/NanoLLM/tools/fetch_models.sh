#!/bin/sh
# Download the TinyStories checkpoints (MIT, Andrej Karpathy, huggingface.co/karpathy/tinyllamas)
# and the llama2.c tokenizers, then quantize them to the int8 format NanoLLM reads.
# Nothing here is committed: models/ is in .gitignore.
set -e
cd "$(dirname "$0")/.."
mkdir -p models/src
HF=https://huggingface.co/karpathy/tinyllamas/resolve/main
L2C=https://raw.githubusercontent.com/karpathy/llama2.c/master
get() { [ -s "$2" ] || curl -fL --retry 3 -o "$2" "$1"; }
get $HF/stories260K/stories260K.bin models/src/stories260K.bin
get $HF/stories260K/tok512.bin      models/tok512.bin
get $HF/stories15M.bin              models/src/stories15M.bin
get $HF/stories42M.bin              models/src/stories42M.bin
get $L2C/tokenizer.bin              models/tokenizer.bin
python3 tools/quantize_legacy.py models/src/stories260K.bin models/stories260K.bin --gs 64
python3 tools/quantize_legacy.py models/src/stories15M.bin  models/stories15M.bin  --gs 64
python3 tools/quantize_legacy.py models/src/stories42M.bin  models/stories42M.bin  --gs 64 --max-seq 512
ls -l models
