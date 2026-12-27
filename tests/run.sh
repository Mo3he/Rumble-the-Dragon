#!/bin/sh
# Tests the game's rules and the clip decoder. Needs only a C compiler.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
CC=${CC:-cc}
FLAGS="-Wall -Wextra -Werror -fsanitize=address,undefined"
$CC $FLAGS -o "$tmp/game" tests/test_game.c app/game.c -lm
$CC $FLAGS -o "$tmp/wav" tests/test_wav.c app/wav.c
"$tmp/game"
for clip in app/clips/*.wav; do
    "$tmp/wav" "$clip" > "$tmp/pcm"
    [ -s "$tmp/pcm" ] || { echo "$clip is empty"; exit 1; }
done
echo "all clips decode"
