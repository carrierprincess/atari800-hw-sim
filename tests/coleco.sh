#!/bin/bash
# The ColecoVision's tests: its board of chip blocks, powered with no cartridge, its RF lead into a
# television; the VDP's frames checked pixel for pixel against MAME's coleco driver.
#
# Needs, outside the repository (nothing here ships Coleco's ROM or MAME's code):
#   COLECO_BIOS  the console's 8K BIOS (U2) (default
#                /home/user/dev/research/references/coleco/roms/coleco/313_10031-4005_73108a.u2)
#   COLECO_ZIPS  MAME's rompath holding coleco.zip (default /home/user/dev/research/references/coleco/roms/zips)
#   MAME         MAME, with its coleco driver (default mame from the PATH)
#   CV_SHOTS     where the side-by-side picture and the set's picture go (default /home/user/dev/temp/fuji-coleco)
# Without the BIOS nothing runs, and without MAME the comparison cannot run: both are failures.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-coleco.XXXXXX")
BIOS=${COLECO_BIOS:-/home/user/dev/research/references/coleco/roms/coleco/313_10031-4005_73108a.u2}
ZIPS=${COLECO_ZIPS:-/home/user/dev/research/references/coleco/roms/zips}
MAME_BIN=${MAME:-mame}
SHOTS=${CV_SHOTS:-/home/user/dev/temp/fuji-coleco}
mkdir -p "$SHOTS"
fail=0
CV_SRC="src/blocks/colecovision/colecovision.c src/blocks/colecovision/board_data.c src/blocks/z80/z80.c
  src/chips/z80_impl.c src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/memparts.c src/chips/chip_record.c src/blocks/sram2114/sram2114.c src/blocks/sn74138/sn74138.c
  src/blocks/sn7405/sn7405.c src/blocks/sn7474/sn7474.c src/blocks/sn74541/sn74541.c src/blocks/ttl7400/ttl7400.c
  src/blocks/ttl/ttl.c src/blocks/tms9928a/tms9928a.c src/chips/tms9928a.c src/blocks/dram4116/dram4116.c
  src/blocks/sn76489/sn76489.c src/chips/sn76489.c src/blocks/monitor/monitor.c src/tv.c src/png_out.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c"
inc="-Isrc -Isrc/chips -Iroms -Itests/blocks"
if ! { gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/cv.o" tests/blocks/colecovision_test.c &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/cvb.o" src/blocks/colecovision/colecovision.c &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/cv_test" "$OUT/cv.o" $CV_SRC -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi

# the chips on their own, driven at their pins
CHIPS_SRC="src/blocks/dram4116/dram4116.c src/blocks/sn7405/sn7405.c src/blocks/sn74138/sn74138.c src/blocks/sn7474/sn7474.c
  src/blocks/sn74541/sn74541.c src/blocks/sn76489/sn76489.c src/chips/sn76489.c src/graph/graph.c src/graph/state.c"
for t in "coleco-chips tests/blocks/coleco_chips_test.c $CHIPS_SRC" \
         "tms9928a tests/blocks/tms9928a_test.c src/blocks/tms9928a/tms9928a.c src/chips/tms9928a.c src/graph/graph.c src/graph/state.c"; do
    set -- $t
    name=$1 src=$2; shift 2
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/$name" "$src" "$@" -lm > "$OUT/$name.log" 2>&1 &&
       "$OUT/$name" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; fail=$((fail + 1)); fi
done

# the board's table in src/ is what its generator makes
if python3 -I tools/gen_colecovision_board.py > "$OUT/board_data.c" 2> "$OUT/board.log" &&
   cmp -s "$OUT/board_data.c" src/blocks/colecovision/board_data.c
then echo "PASS  board-table colecovision"
else echo "FAIL  board-table colecovision   (src/blocks/colecovision/board_data.c differs from tools/gen_colecovision_board.py)"; fail=$((fail + 1)); fi

# the hand controller cabled to controller jack 1: its contacts reach the board's input lines
if [ -f "$BIOS" ] &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/cc.o" tests/blocks/coleco_controller_test.c > "$OUT/cc.log" 2>&1 &&
   gcc -std=gnu11 -O2 -w $inc -o "$OUT/cc_test" "$OUT/cc.o" src/blocks/coleco_controller/coleco_controller.c $CV_SRC -lm -lpthread >> "$OUT/cc.log" 2>&1 &&
   CV_BIOS="$BIOS" "$OUT/cc_test" > "$OUT/cc.out" 2>&1
then echo "PASS  controller   ($(tail -1 "$OUT/cc.out"))"
else echo "FAIL  controller   (see $OUT/cc.log and $OUT/cc.out)"; fail=$((fail + 1)); fi

# The BIOS from power on to its title screen (no cartridge: "TURN GAME OFF ..."). Our frames count
# from power on, and the console's reset network holds the processor for about two frames; MAME
# starts at once, so its frame n is our frame n + 2. The reset network's delay is not a whole number
# of frames, so while the BIOS is drawing (to our frame 19) a frame can catch a write at a different
# line than MAME's does; those frames are compared and reported but not counted. From frame 20 the
# title screen is finished, and every pixel of every frame must match.
if [ ! -f "$BIOS" ]; then
    echo "FAIL  bios-title   (not run: no BIOS at $BIOS)"; fail=$((fail + 1))
else
    if CV_BIOS="$BIOS" CV_FRAMES=100 CV_DUMP="$(seq -s, 4 99)" CV_OUT="$OUT/ours" "$OUT/cv_test" > "$OUT/title.out" 2>&1
    then echo "PASS  bios-title-tv   ($(grep 'real time' "$OUT/title.out"); $(grep '^set:' "$OUT/title.out"))"
         cp "$OUT/ours_00099_tv.png" "$SHOTS/bios-title_tv.png" 2>/dev/null
    else echo "FAIL  bios-title-tv   (see $OUT/title.out)"; fail=$((fail + 1)); fi
    # J4 pin 8 lifted: the RF board gets no subcarrier, so the set gets no burst and no chroma and
    # shows the title in black and white, as a console with that fault does
    if CV_BIOS="$BIOS" CV_FRAMES=30 CV_FAULT=CV_J4.8:open CV_COLOR=off CV_OUT="$OUT/subc" "$OUT/cv_test" > "$OUT/subc.out" 2>&1
    then echo "PASS  subcarrier-open   ($(grep '^set:' "$OUT/subc.out"))"
    else echo "FAIL  subcarrier-open   (see $OUT/subc.out)"; fail=$((fail + 1)); fi
    if command -v "$MAME_BIN" > /dev/null &&
       (cd "$OUT" && CV_MAME_OUT="$OUT/mame" CV_MAME_DUMP="$(seq -s, 2 97)" CV_MAME_FRAMES=98 \
        "$MAME_BIN" coleco -rompath "$ZIPS" -video none -sound none -nothrottle -skip_gameinfo \
        -autoboot_script "$OLDPWD/tests/coleco_mame.lua" > "$OUT/mame.log" 2>&1) &&
       { python3 -I tests/coleco_compare.py "$OUT/ours" "$OUT/mame" 4 19 2 > "$OUT/drawing.cmp" 2>&1; true; } &&
       python3 -I tests/coleco_compare.py "$OUT/ours" "$OUT/mame" 20 99 2 "$SHOTS" bios-title > "$OUT/title.cmp" 2>&1
    then echo "PASS  bios-title-mame   ($(tail -1 "$OUT/title.cmp"); while drawing: $(tail -1 "$OUT/drawing.cmp"))"
    else echo "FAIL  bios-title-mame   (see $OUT/title.cmp and $OUT/mame.log)"; fail=$((fail + 1)); fi
fi

# CV_KEEP=1 keeps the frames and logs for a look after a pass
[ $fail -eq 0 ] && [ -z "${CV_KEEP:-}" ] && rm -rf "$OUT"
[ -n "${CV_KEEP:-}" ] && echo "kept $OUT"
exit $fail
