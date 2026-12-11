#!/bin/bash
# The Commodore 64's tests: its chips as blocks and its board, checked against VICE.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-c64.XXXXXX)
fail=0
C64_SRC="src/blocks/c64/c64.c src/blocks/c64/board_data.c src/blocks/mos6510/mos6510.c
  src/blocks/mos251715/mos251715.c src/blocks/mos656x/mos656x.c src/blocks/mos8701/mos8701.c
  src/blocks/rom/rom.c src/blocks/dram41464/dram41464.c src/blocks/sram2114/sram2114.c src/blocks/ttl/ttl.c src/blocks/mos6526/mos6526.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c
  src/graph/state.c src/net_sim_state.c src/chips/chip_record.c"
run() { # name, test source, sources
    local name=$1 inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$name.o" "$2" 2> "$OUT/$name.log" &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/$name" "$OUT/$name.o" $3 -lm -lpthread 2>> "$OUT/$name.log" &&
       "$OUT/$name" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; fail=$((fail + 1)); fi
}
run c64-pla tests/blocks/c64_pla_test.c "src/blocks/mos251715/mos251715.c src/graph/graph.c src/graph/state.c"
run c64-boot tests/blocks/c64_boot_test.c "$C64_SRC"
# VICE's picture of the same boot, as color numbers: its colodore palette exactly (no video
# filter, neutral color controls), about three seconds after power-on
ROMS=${C64_ROMS:-/usr/share/vice/C64}
if command -v x64sc > /dev/null && command -v xvfb-run > /dev/null; then
    timeout 120 xvfb-run -a x64sc -default -drive8type 0 -sounddev dummy -warp -VICIIfilter 0 \
        -VICIIextpal -VICIIpalette colodore.vpl -VICIIsaturation 1000 -VICIIcontrast 1000 \
        -VICIIbrightness 1000 -VICIIgamma 1000 -VICIItint 1000 -limitcycles 3000000 \
        -exitscreenshot "$OUT/vice_boot.png" > "$OUT/vice.log" 2>&1
    python3 -I tools/vice_shot_to_dots.py "$OUT/vice_boot.png" "$ROMS/colodore.vpl" "$OUT/vice_boot.dots" >> "$OUT/vice.log" 2>&1
fi
export C64_VICE_DOTS="$OUT/vice_boot.dots" C64_SHOTS="$OUT"
run c64-keyboard tests/blocks/c64_keyboard_test.c "$C64_SRC src/blocks/c64_keyboard/c64_keyboard.c src/tv.c src/blocks/monitor/monitor.c src/png_out.c"
run c64-serial tests/blocks/c64_serial_test.c "$C64_SRC src/blocks/c64_keyboard/c64_keyboard.c"
run c64-modes tests/blocks/c64_modes_test.c "$C64_SRC src/blocks/c64_keyboard/c64_keyboard.c"
# VICE's references for the FujiOS image the cart test boots, made by VICE running that image and
# kept by its hash (with the labels' and the tool's), so a rebuilt image is compared with itself
CRT=${C64_FUJIOS_CRT:-/home/user/dev/projects/fuji-basic/build/fujios-c64.crt}
LAB=${C64_FUJIOS_LAB:-$(dirname "$CRT")/c64/common.lab}
if [ -f "$CRT" ] && [ -f "$LAB" ] && command -v x64sc > /dev/null && command -v xvfb-run > /dev/null; then
    key=$(cat "$CRT" "$LAB" tools/vice_fujios_ref.py tools/vice_shot_to_dots.py | sha256sum | cut -c1-24)
    export C64_FUJIOS_REF="${C64_FUJIOS_REF_CACHE:-$HOME/.cache/fujibench/vice-fujios}/$key"
    [ -f "$C64_FUJIOS_REF/done" ] ||
        python3 -I tools/vice_fujios_ref.py "$CRT" "$LAB" "$ROMS/colodore.vpl" "$C64_FUJIOS_REF" > "$OUT/vice_fujios.log" 2>&1
fi
run c64-cart tests/blocks/c64_cart_test.c "$C64_SRC src/blocks/easyflash/easyflash.c src/blocks/c64_keyboard/c64_keyboard.c"
run c64-colorram tests/blocks/c64_colorram_test.c "$C64_SRC src/blocks/c64_keyboard/c64_keyboard.c"
run c64-video tests/blocks/c64_video_test.c "$C64_SRC src/tv.c src/blocks/monitor/monitor.c src/png_out.c"
run c64-power tests/blocks/c64_power_test.c "$C64_SRC"
exit $fail
