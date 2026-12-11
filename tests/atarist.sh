#!/bin/bash
# The Atari ST's tests: its chips as blocks and its board, checked against Musashi (the 68000's
# instructions) and Hatari (the machine).
#
# The referees are not part of fujibench and are found outside it:
#   MUSASHI_DIR   a Musashi checkout (default /home/user/dev/vendor/musashi)
# A test whose referee or ROM is missing says "not run" and counts as a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-atarist.XXXXXX)
fail=0
INC="-Isrc -Isrc/chips"

notrun() { echo "FAIL  $1   (not run: $2)"; fail=$((fail + 1)); }

# Musashi, built from its own checkout into the scratch folder, with address errors and trace on
MUSASHI_DIR=${MUSASHI_DIR:-/home/user/dev/vendor/musashi}
musashi_ok=0
if [ -f "$MUSASHI_DIR/m68kmake.c" ]; then
    M="$OUT/musashi"
    mkdir -p "$M"
    sed -e 's/#define M68K_EMULATE_ADDRESS_ERROR .*/#define M68K_EMULATE_ADDRESS_ERROR M68K_OPT_ON/' \
        -e 's/#define M68K_EMULATE_TRACE .*/#define M68K_EMULATE_TRACE M68K_OPT_ON/' "$MUSASHI_DIR/m68kconf.h" > "$M/conf.h"
    if gcc -O2 -o "$M/m68kmake" "$MUSASHI_DIR/m68kmake.c" 2> "$M/build.log" &&
       (cd "$M" && ./m68kmake . "$MUSASHI_DIR/m68k_in.c" >> build.log 2>&1) &&
       gcc -O2 -w -DMUSASHI_CNF='"conf.h"' -I"$M" -I"$MUSASHI_DIR" -c "$MUSASHI_DIR/m68kcpu.c" -o "$M/m68kcpu.o" 2>> "$M/build.log" &&
       gcc -O2 -w -DMUSASHI_CNF='"conf.h"' -I"$M" -I"$MUSASHI_DIR" -c "$MUSASHI_DIR/m68kdasm.c" -o "$M/m68kdasm.o" 2>> "$M/build.log" &&
       gcc -O2 -w -DMUSASHI_CNF='"conf.h"' -I"$M" -I"$MUSASHI_DIR" -c "$M/m68kops.c" -o "$M/m68kops.o" 2>> "$M/build.log" &&
       gcc -O2 -w -I"$MUSASHI_DIR/softfloat" -c "$MUSASHI_DIR/softfloat/softfloat.c" -o "$M/softfloat.o" 2>> "$M/build.log"
    then musashi_ok=1; fi
fi

# The 68000 against Musashi: a million random instructions on the processor model, and 300 000
# through the MC68000 block's pins with this test as the board.
if [ $musashi_ok = 1 ]; then
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror -DMUSASHI_CNF='"conf.h"' -I"$M" -I"$MUSASHI_DIR" $INC \
           -o "$OUT/m68000_musashi" tests/blocks/m68000_musashi_test.c src/chips/m68000.c \
           src/blocks/mc68000/mc68000.c src/graph/graph.c "$M"/*.o -lm 2> "$OUT/m68000.log"; then
        for mode in "1000000 9" "300000 11 pins"; do
            [ "${mode##* }" = pins ] && name=m68000-block-pins || name=m68000-musashi
            if "$OUT/m68000_musashi" $mode > "$OUT/$name.out" 2>&1
            then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
            else echo "FAIL  $name   (see $OUT/$name.out)"; fail=$((fail + 1)); fi
        done
    else
        echo "FAIL  m68000-musashi   (does not build, see $OUT/m68000.log)"; fail=$((fail + 1))
    fi
else
    notrun m68000-musashi "no Musashi checkout at $MUSASHI_DIR, or it did not build"
fi

# The ST's other chips as blocks, each driven at its pins by its own test.
chiptest() {
    local name=$1 test=$2; shift 2
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $INC -o "$OUT/$name" "$test" "$@" src/graph/graph.c -lm \
           2> "$OUT/$name.log"; then
        if "$OUT/$name" > "$OUT/$name.out" 2>&1
        then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
        else echo "FAIL  $name   (see $OUT/$name.out)"; fail=$((fail + 1)); fi
    else
        echo "FAIL  $name   (does not build, see $OUT/$name.log)"; fail=$((fail + 1))
    fi
}
chiptest dram41256 tests/blocks/dram41256_test.c src/blocks/dram41256/dram41256.c
chiptest st-ttl tests/blocks/st_ttl_test.c src/blocks/sn74373/sn74373.c src/blocks/sn74244/sn74244.c src/blocks/sn7402/sn7402.c
chiptest sm124 tests/blocks/sm124_test.c src/blocks/sm124/sm124.c
chiptest mc68901 tests/blocks/mc68901_test.c src/blocks/mc68901/mc68901.c
chiptest mc6850 tests/blocks/mc6850_test.c src/blocks/mc6850/mc6850.c
chiptest ym2149 tests/blocks/ym2149_test.c src/blocks/ym2149/ym2149.c
chiptest st_shifter tests/blocks/st_shifter_test.c src/blocks/st_shifter/st_shifter.c
chiptest wd1772 tests/blocks/wd1772_test.c src/chips/wd1772.c src/blocks/wd1772/wd1772.c
chiptest atarist_dma tests/blocks/atarist_dma_test.c src/blocks/atarist_dma/atarist_dma.c src/blocks/wd1772/wd1772.c src/chips/wd1772.c
chiptest st_glue tests/blocks/st_glue_test.c src/blocks/st_glue/st_glue.c src/blocks/atarist_dma/atarist_dma.c src/blocks/wd1772/wd1772.c src/chips/wd1772.c
chiptest st_mmu tests/blocks/st_mmu_test.c src/blocks/st_mmu/st_mmu.c
chiptest hd6301 tests/blocks/hd6301_test.c src/chips/hd6301.c src/blocks/hd6301/hd6301.c
chiptest atarist_keyboard tests/blocks/atarist_keyboard_test.c src/chips/hd6301.c src/blocks/hd6301/hd6301.c src/blocks/atarist_keyboard/atarist_keyboard.c

exit $fail
