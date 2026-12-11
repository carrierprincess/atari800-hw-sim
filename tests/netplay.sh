#!/bin/bash
# FujiMesh lockstep netplay on the bench: two Atari 800XLs, each with its own FujiNet, play
# through a FujiMesh relay on 127.0.0.1:9810, run here for each step and stopped by its pid.
#   duel      the assembly test game (fuji-basic tests/netplay/duel.s): 3,000 ticks compared
#             tick by tick, a forced desync healed by a push, no torn frames
#   basic     a Fuji BASIC program using NETPLAY (fuji-basic tests/netplay/count.bas) on the
#             Fuji BASIC cartridge: 600 ticks, a forced desync healed, a trapped error
#   basic-lag the same with 150 ms added by the relay each way
#
# usage: tests/netplay.sh RELAY FUJI_BASIC_DIR
#   RELAY           the fujimesh-relay program
#   FUJI_BASIC_DIR  a fuji-basic checkout with build/fuji.car, build/np_blob.inc and
#                   build/netplay/duel.xex built (tools/build_cart.py, tests/netplay/build.sh)
# Real time: about 12 minutes.
cd "$(dirname "$0")/.."
RELAY=$1 FB=$2
if [ ! -x "$RELAY" ] || [ ! -f "$FB/build/fuji.car" ] || [ ! -f "$FB/build/netplay/duel.xex" ]; then
    echo "usage: $0 RELAY FUJI_BASIC_DIR (with build/fuji.car and build/netplay/duel.xex built)"; exit 2
fi
RELAY=$(realpath "$RELAY") FB=$(realpath "$FB")
if ss -ltn 2>/dev/null | grep -q '127.0.0.1:9810 \|\*:9810 \|0.0.0.0:9810 '; then
    echo "FAIL  port 9810 is in use: another relay is running"; exit 1
fi
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-netplay.XXXXXX")
fail=0
inc="-Isrc -Isrc/chips -Iroms -Ifirmware/cart"
MACHINE_SRC=$(sed -n '/^MACHINE_SRC="/,/"$/p' tests/units.sh | tr -d '"' | sed 's/MACHINE_SRC=//')
FUJINET_SRC=$(sed -n '/^FUJINET_SRC="/,/"$/p' tests/units.sh | tr -d '"' | sed 's/FUJINET_SRC=//')
ALL=$(echo $MACHINE_SRC $FUJINET_SRC src/net_sim_state.c src/graph/state.c src/blocks/cart/cart.c \
      firmware/cart/mapper.c src/paste.c | tr ' ' '\n' | sort -u | tr '\n' ' ')
for t in netplay_test netplay_basic_test; do
    if ! { gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$t.o" tests/blocks/$t.c &&
           gcc -std=gnu11 -O2 -w $inc -o "$OUT/$t" "$OUT/$t.o" $ALL -lm -lpthread; } > "$OUT/$t.build" 2>&1; then
        echo "FAIL  build $t   (see $OUT/$t.build)"; exit 1
    fi
done

step() { # name, relay flags..., --, the test and its arguments
    local name=$1 flags=() rpid; shift
    while [ "$1" != "--" ]; do flags+=("$1"); shift; done; shift
    mkdir -p "$OUT/$name"
    "$RELAY" --bind 127.0.0.1 --port 9810 "${flags[@]}" > "$OUT/$name/relay.log" 2>&1 &
    rpid=$!
    sleep 0.5
    if (cd "$OUT/$name" && timeout 1200 "$@") > "$OUT/$name/run.txt" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name/run.txt"))"
    else echo "FAIL  $name   (see $OUT/$name/run.txt)"; fail=$((fail + 1)); fi
    kill "$rpid" 2>/dev/null; wait "$rpid" 2>/dev/null
}
step duel -- "$OUT/netplay_test" "$FB/build/netplay/duel.xex" "$FB/build/netplay/duel.lab" . base 3000
step basic -- "$OUT/netplay_basic_test" "$FB/build/fuji.car" "$FB/build/np_blob.inc" "$FB/tests/netplay/count.bas" .
step basic-lag --lag-ms 150 -- "$OUT/netplay_basic_test" "$FB/build/fuji.car" "$FB/build/np_blob.inc" \
    "$FB/tests/netplay/count.bas" .
echo "pictures and logs: $OUT"
exit $fail
