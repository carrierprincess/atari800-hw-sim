#!/bin/sh
# a5200_cc65_carts.sh - builds cc65's own Atari 5200 sample (samples/atari5200/hello.c) into 5200
# cartridge images, from the owner's checkout of cc65, for the cartridge block's tests.
#
#   tools/a5200_cc65_carts.sh [CC65_DIR] [OUT_DIR]
#
# CC65_DIR is a built cc65 checkout (default: $CC65_DIR, else ~/dev/vendor/cc65). OUT_DIR gets
# hello-16k.bin and hello-32k.bin (default: ~/.cache/fujibench/a5200/carts), outside the
# repository. cc65's atari5200.cfg takes __CARTSIZE__ $4000 (laid out for the 16K one-chip
# board, $8000-$BFFF) or $8000 (the 32K board); it makes no 4K, 8K or two-chip images. The build
# runs in a scratch folder, so the checkout is left as it was.
set -eu
CC=${1:-${CC65_DIR:-$HOME/dev/vendor/cc65}}
OUT=${2:-$HOME/.cache/fujibench/a5200/carts}
SRC="$CC/samples/atari5200/hello.c"
[ -x "$CC/bin/cl65" ] && [ -f "$SRC" ] || { echo "a5200_cc65_carts: no built cc65 at $CC" >&2; exit 1; }
mkdir -p "$OUT"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/a5200-cc65.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
cp "$SRC" "$WORK/hello.c"
for kb in 16 32; do
    size=$((kb * 1024))
    (cd "$WORK" && CC65_HOME="$CC" "$CC/bin/cl65" -t atari5200 -O -C "$CC/cfg/atari5200.cfg" \
        -Wl -D__CARTSIZE__=$size -o "hello-${kb}k.bin" hello.c 2> build.log) ||
        { cat "$WORK/build.log" >&2; exit 1; }
    n=$(wc -c < "$WORK/hello-${kb}k.bin")
    [ "$n" -eq "$size" ] || { echo "a5200_cc65_carts: hello-${kb}k.bin is $n bytes" >&2; exit 1; }
    cp "$WORK/hello-${kb}k.bin" "$OUT/"
done
echo "a5200_cc65_carts: $OUT/hello-16k.bin $OUT/hello-32k.bin (cc65 $(git -C "$CC" rev-parse --short HEAD 2>/dev/null || echo '?'))"
