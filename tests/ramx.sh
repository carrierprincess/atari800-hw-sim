#!/bin/bash
# RAM upgrades on the 130XE through the board's chip sockets, run with real demos.
#   tests/ramx.sh LEVEL.xex [FRAMES]
#   RAMX_UNIFIED=unified.xex RAMX_BASIC=ATARIBAS.ROM tests/ramx.sh LEVEL.xex [FRAMES]
# The demos and the BASIC image are not in the repository. Checks:
#   - the stock 130XE stays in Level's "requires" loop;
#   - with srambo_1 (RAMBO, PB6 wire) Level leaves it;
#   - the fast path's learned socket cycles give the same frames, PC and picture, as full cycles;
#   with RAMX_UNIFIED and RAMX_BASIC (Atari BASIC rev C, for the U1MB's BASIC slot 0):
#   - the stock 130XE stays in Unified's "requires 1MB" loop ($3B17);
#   - with the Ultimate1MB, its flash built from firmware/u1mb, Unified leaves it;
#   - learned and full socket cycles agree there too.
cd "$(dirname "$0")/.."
xex=${1:?usage: tests/ramx.sh LEVEL.xex [FRAMES]}
frames=${2:-1600}
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-ramx.XXXXXX")
MACHINE_SRC=$(sed -n '/^MACHINE_SRC="/,/"$/p' tests/units.sh | tr -d '"' | sed 's/^MACHINE_SRC=//')
inc="-Isrc -Isrc/chips -Iroms -Ifirmware/cart"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/run.o" tests/blocks/ramx_run.c &&
gcc -std=gnu11 -O2 -w $inc -o "$OUT/ramx_run" "$OUT/run.o" src/blocks/srambo/srambo.c src/chips/as6c4008.c \
    src/blocks/u1mb/u1mb.c src/chips/sst39sf040.c \
    $MACHINE_SRC -lm -lpthread || { echo "FAIL  build"; exit 1; }
fail=0
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; fail=$((fail + 1)); fi; }
"$OUT/ramx_run" "$xex" "$OUT" 400 0 --board none --hashes "$OUT/stock.txt" > "$OUT/stock.log"
check "stock 130XE: Level stays in its requires loop" \
    '[ "$(awk '\''$1 >= 300 && !($2 >= "2459" && $2 <= "2474") {n++} END {print n+0}'\'' "$OUT/stock.txt")" = 0 ]'
"$OUT/ramx_run" "$xex" "$OUT" "$frames" 0 --cycles all --hashes "$OUT/all.txt" > "$OUT/all.log"
"$OUT/ramx_run" "$xex" "$OUT" "$frames" 0 --cycles learned --hashes "$OUT/learned.txt" > "$OUT/learned.log"
check "srambo_1: Level leaves its requires loop" \
    '[ "$(awk '\''$1 >= 300 && !($2 >= "2459" && $2 <= "2474") {n++} END {print n+0}'\'' "$OUT/learned.txt")" -gt 0 ]'
check "srambo_1: learned socket cycles match full cycles over $frames frames" 'cmp -s "$OUT/all.txt" "$OUT/learned.txt"'
echo "srambo_1 speed (full / learned): $(tail -1 "$OUT/all.log" | sed 's/.*, //') / $(tail -1 "$OUT/learned.log" | sed 's/.*, //')"
if [ -n "${RAMX_UNIFIED:-}" ] && [ -n "${RAMX_BASIC:-}" ]; then
    firmware/u1mb/build.sh "$OUT/fw" "$RAMX_BASIC" > "$OUT/fw.log" 2>&1 || { echo "FAIL  u1mb firmware build"; exit 1; }
    "$OUT/ramx_run" "$RAMX_UNIFIED" "$OUT" 600 0 --board none --hashes "$OUT/ustock.txt" > "$OUT/ustock.log"
    check "stock 130XE: Unified stays in its requires loop" \
        '[ "$(awk '\''$1 >= 500 && $2 != "3B17" {n++} END {print n+0}'\'' "$OUT/ustock.txt")" = 0 ]'
    "$OUT/ramx_run" "$RAMX_UNIFIED" "$OUT" "$frames" 0 --board u1mb --flash "$OUT/fw/u1mb.rom" --cycles all \
        --hashes "$OUT/uall.txt" > "$OUT/uall.log"
    "$OUT/ramx_run" "$RAMX_UNIFIED" "$OUT" "$frames" 0 --board u1mb --flash "$OUT/fw/u1mb.rom" --cycles learned \
        --hashes "$OUT/ulearned.txt" > "$OUT/ulearned.log"
    check "Ultimate1MB: Unified leaves its requires loop" \
        '[ "$(awk '\''$1 >= 500 && $2 != "3B17" {n++} END {print n+0}'\'' "$OUT/ulearned.txt")" -gt 0 ]'
    check "Ultimate1MB: learned socket cycles match full cycles over $frames frames" \
        'cmp -s "$OUT/uall.txt" "$OUT/ulearned.txt"'
    echo "Ultimate1MB speed (full / learned): $(tail -1 "$OUT/uall.log" | sed 's/.*, //') / $(tail -1 "$OUT/ulearned.log" | sed 's/.*, //')"
fi
[ $fail = 0 ] && rm -rf "$OUT"
exit $fail
