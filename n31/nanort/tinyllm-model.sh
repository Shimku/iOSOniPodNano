#!/bin/sh
# Make a Tiny LLM model file: tinyllm-model.sh 260K|15M|42M WORKDIR OUT
# Downloads the llama2.c TinyStories checkpoint and tokenizer once into
# WORKDIR/cache (or uses TLLM_CACHE if set), then runs nano7kit's mkmodel.py.
set -e
model=$1; dir=$2; out=$3
cache=${TLLM_CACHE:-$dir/cache}
mkdir -p "$cache"
HF=https://huggingface.co/karpathy/tinyllamas/resolve/0bd21da7698eaf29a0d7de3992de8a46ef624add
LC=https://raw.githubusercontent.com/karpathy/llama2.c/350e04fe35433e6d2941dce5a1f53308f87058eb
case "$model" in
  260K) ckpt=stories260K.bin; tok=tok512.bin; ckurl=$HF/stories260K/stories260K.bin; tokurl=$HF/stories260K/tok512.bin ;;
  15M)  ckpt=stories15M.bin;  tok=tokenizer.bin; ckurl=$HF/stories15M.bin; tokurl=$LC/tokenizer.bin ;;
  42M)  ckpt=stories42M.bin;  tok=tokenizer.bin; ckurl=$HF/stories42M.bin; tokurl=$LC/tokenizer.bin ;;
  *) echo "unknown model $model (260K, 15M or 42M)"; exit 2 ;;
esac
[ -f "$cache/$ckpt" ] || curl -fL "$ckurl" -o "$cache/$ckpt"
[ -f "$cache/$tok" ] || curl -fL "$tokurl" -o "$cache/$tok"
python3 "$dir/src/mkmodel.py" "$cache/$ckpt" "$cache/$tok" "$out" --seq 256
