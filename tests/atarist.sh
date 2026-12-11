#!/bin/bash
# The Atari ST's tests: its chips as blocks and its board, checked against Musashi (the 68000's
# instructions) and Hatari (the machine).
#
# The referees are not part of fujibench and are found outside it:
#   MUSASHI_DIR   a Musashi checkout (default /home/user/dev/vendor/musashi)
#   HATARI        the Hatari program (default: hatari on the PATH, else the build in
#                 /home/user/dev/temp/fuji-st/hatari-build)
# and the ROMs, which are never part of fujibench:
#   A800HW_ST_TOS     a 192K Atari TOS image (no default: Atari's ROMs are not in the references)
#   A800HW_ST_EMUTOS  a 192K EmuTOS image (default: etos192us.img from the EmuTOS 1.4 release
#                     zip in the references folder)
# The boot tests run a whole 520ST for about 18 s of its time (some 15 minutes here) and put
# their pictures beside Hatari's in ST_SHOTS (default /home/user/dev/temp/fuji-st/shots).
# A test whose referee is missing says "not run" and counts as a failure; a boot test with no
# TOS image says SKIP (not run), as the 2600's Stella cases do.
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
chiptest atarist_mouse tests/blocks/atarist_mouse_test.c src/blocks/atarist_mouse/atarist_mouse.c

# The 520ST on the bench: the board block with its chips, the SM124 on its monitor socket, the
# keyboard on its lead and a mouse in its mouse port, the TOS image burned onto six 27C256s by the
# EPROM programmer and put in the six ROM sockets.
# Powered on and run to the desktop; the monitor's picture is compared with Hatari's (the same
# TOS, a 520ST with a monochrome monitor) at fixed fields. At field 1200 the desktop must match
# Hatari's to the pixel. Then the mouse rolls 200 steps right and 100 up (in Hatari, the same
# counts given to its IKBD), and the pointer must move as far as Hatari's does.
SHOTS=${ST_SHOTS:-/home/user/dev/temp/fuji-st/shots}
HATARI=${HATARI:-$(command -v hatari || echo /home/user/dev/temp/fuji-st/hatari-build/src/hatari)}
FIELDS="150 300 600 900 1200"
ST_SRC="src/blocks/atarist/atarist.c src/blocks/atarist/board_data.c src/blocks/mc68000/mc68000.c src/chips/m68000.c
    src/blocks/st_glue/st_glue.c src/blocks/st_mmu/st_mmu.c src/blocks/st_shifter/st_shifter.c
    src/blocks/mc68901/mc68901.c src/blocks/mc6850/mc6850.c src/blocks/ym2149/ym2149.c
    src/blocks/atarist_dma/atarist_dma.c src/blocks/wd1772/wd1772.c src/chips/wd1772.c
    src/blocks/sn74373/sn74373.c src/blocks/sn74244/sn74244.c src/blocks/sn7402/sn7402.c src/blocks/sn7405/sn7405.c
    src/blocks/sn7474/sn7474.c src/blocks/ttl7400/ttl7400.c src/blocks/ne556/ne556.c src/blocks/dram41256/dram41256.c
    src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c
    src/graph/state.c src/png_out.c src/blocks/sm124/sm124.c src/blocks/atarist_keyboard/atarist_keyboard.c
    src/blocks/atarist_mouse/atarist_mouse.c src/blocks/hd6301/hd6301.c src/chips/hd6301.c
    src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/memparts.c src/chips/chip_record.c
    src/blocks/eprom_programmer/eprom_programmer.c"
boot_built=0
if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $INC -Itests/blocks -o "$OUT/atarist_boot" tests/blocks/atarist_boot_test.c \
       $ST_SRC src/graph/graph.c -lm -lpthread 2> "$OUT/atarist_boot.log" &&
   python3 tools/ikbd/asm6301.py tools/ikbd/ikbd.s -o "$OUT/ikbd.bin" >> "$OUT/atarist_boot.log" 2>&1
then boot_built=1; fi

boottest() {
    local name=$1 image=$2
    if [ -z "$image" ] || [ ! -r "$image" ]; then
        echo "SKIP  $name   (not run: no TOS image${image:+ at $image})"; return
    fi
    if [ $boot_built = 0 ]; then echo "FAIL  $name   (does not build, see $OUT/atarist_boot.log)"; fail=$((fail + 1)); return; fi
    if [ ! -x "$HATARI" ]; then notrun "$name" "no Hatari at $HATARI"; return; fi
    local d="$SHOTS/$name" h="$OUT/$name-hatari"
    mkdir -p "$d" "$h"
    echo "      $name: $(sha256sum "$image" | cut -c1-64)  $image"
    : > "$h/run.ini"
    for f in $FIELDS 1300; do
        echo "b VBL = $f :trace :file $h/shot$f.ini" >> "$h/run.ini"
        echo "screenshot $h/hatari$f.png" > "$h/shot$f.ini"
    done
    (SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy "$HATARI" --tos "$image" --machine st --memsize 0 \
         --monitor mono --sound off --drive-a off --drive-b off --statusbar off --drive-led off --confirm-quit no \
         --cmd-fifo "$h/fifo" --parse "$h/run.ini" --run-vbls 1310 > "$h/hatari.log" 2>&1) &
    local hpid=$!
    # Hatari's mouse: the same 200 counts right and 100 up, given to its IKBD through the command
    # FIFO once its field 1200 is saved (Hatari runs on while the shell waits, so the move lands a
    # few fields after 1200; the desktop is still then)
    (until [ -s "$h/hatari1200.png" ] || ! kill -0 $hpid 2>/dev/null; do sleep 1; done
     [ -p "$h/fifo" ] && echo "hatari-event mousemove 200 -100" > "$h/fifo") &
    "$OUT/atarist_boot" "$image" "$OUT/ikbd.bin" "$d" "$(echo $FIELDS | tr ' ' ,),1300" move=1200:200,-100 \
        > "$d/run.txt" 2>&1
    local ran=$?
    wait $hpid
    echo "      $name: $(tail -1 "$d/run.txt")"
    if [ $ran != 0 ]; then echo "FAIL  $name   (the ST did not reach field 1300, see $d/run.txt)"; fail=$((fail + 1)); return; fi
    local last=""
    for f in $FIELDS; do
        if [ ! -f "$h/hatari$f.png" ]; then last="no Hatari picture"; echo "      field $f: Hatari saved no picture"; continue; fi
        cp "$h/hatari$f.png" "$d/hatari$f.png"
        last=$(python3 tests/atarist_compare.py "$d/field$f.png" "$h/hatari$f.png" "$d/side$f.png")
        echo "      field $f: $(echo $last | cut -d' ' -f2) pixels differ from Hatari's (of 256000)"
    done
    if [ "$(echo $last | cut -d' ' -f2)" != 0 ]; then
        echo "FAIL  $name   (the desktop at field 1200 is not Hatari's, see $d/side1200.png)"; fail=$((fail + 1)); return
    fi
    echo "PASS  $name   (the desktop at field 1200 matches Hatari's; pictures in $d)"
    local moved ref
    moved=$(python3 tests/atarist_pointer.py "$d/field1200.png" "$d/field1300.png")
    [ -f "$h/hatari1300.png" ] && cp "$h/hatari1300.png" "$d/hatari1300.png"
    ref=$(python3 tests/atarist_pointer.py "$d/hatari1200.png" "$d/hatari1300.png" 2>&1)
    echo "      $name mouse, ours:   $moved"
    echo "      $name mouse, Hatari: $ref"
    local a b
    a=$(echo "$moved" | cut -d' ' -f1-3); b=$(echo "$ref" | cut -d' ' -f1-3)
    if [ "${a%% *}" = MOVED ] && [ "$a" = "$b" ]
    then echo "PASS  $name-mouse   (the pointer moved as Hatari's: ${a#MOVED })"
    else echo "FAIL  $name-mouse   (ours ${a:-nothing}, Hatari's ${b:-nothing})"; fail=$((fail + 1)); fi
}
EMUTOS_ZIP=/home/user/dev/research/references/atarist/roms/emutos/emutos-192k-1.4.zip
if [ -z "$A800HW_ST_EMUTOS" ] && [ -r "$EMUTOS_ZIP" ]; then
    unzip -p "$EMUTOS_ZIP" emutos-192k-1.4/etos192us.img > "$OUT/etos192us.img" && A800HW_ST_EMUTOS="$OUT/etos192us.img"
fi
boottest atarist-boot-tos "$A800HW_ST_TOS"
boottest atarist-boot-emutos "$A800HW_ST_EMUTOS"

exit $fail
