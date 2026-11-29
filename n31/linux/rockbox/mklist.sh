#!/bin/sh
# mklist.sh DIR DEST: gen_init_cpio lines for everything in DIR, placed at
# DEST (folders 755, files 644, programs and codecs 755), sorted.
set -e
src=$1
dest=$2
cd "$src"
find . -mindepth 1 | LC_ALL=C sort | while IFS= read -r p; do
    case "$p" in *[[:space:]]*) echo "mklist.sh: space in $p" >&2; exit 1 ;; esac
    rel=${p#./}
    if [ -d "$p" ]; then
        echo "dir $dest/$rel 755 0 0"
    elif [ -x "$p" ] || [ "${p%.codec}" != "$p" ]; then
        echo "file $dest/$rel $src/$rel 755 0 0"
    else
        echo "file $dest/$rel $src/$rel 644 0 0"
    fi
done
