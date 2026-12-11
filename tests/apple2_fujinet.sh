#!/bin/bash
# An Apple II Plus boots DOS 3.3 from the FujiNet (FujiApple Rev1.1) on its Disk II card and
# catalogs the disk (tests/blocks/fujinet_a2_test.c): the main board, the card in slot 6, the
# FujiApple board with its ESP32-WROVER-E module block running the FujiNet firmware, and a USB
# power adapter are blocks joined by links. It needs a real DOS 3.3 System Master image, which is
# not in the repository: set A800HW_A2_DISK to its path, as tests/smoke.sh does. A800HW_A2_WOZ,
# if set, is a WOZ image to boot as well. FA2_SHOTS, if set, is a folder for pictures of a
# monitor's screen cabled to the computer (catalog, ribbon-pulled, woz; PPM).
# The ROM images are never in the repository either: A800HW_A2_ROM, A800HW_A2_CHARGEN,
# A800HW_A2_P5 and A800HW_A2_P6 name them, and each unset one is taken from
# /home/user/dev/research/references/apple2/roms/. A test without them says "not run" and fails.
cd "$(dirname "$0")/.."
if [ -z "${A800HW_A2_DISK:-}" ] || [ ! -f "${A800HW_A2_DISK:-}" ]; then
    echo "FAIL  Apple II FujiNet test not run: set A800HW_A2_DISK to a real DOS 3.3 System Master image"
    exit 1
fi
OUT=$(mktemp -d /tmp/fujibench-a2fn.XXXXXX)
inc="-Isrc -Isrc/chips -Itests/blocks"
MINE="src/blocks/fujinet_a2/fujiapple.c src/blocks/esp32/esp32.c src/blocks/esp32/fw_fujinet_apple2.c
  src/blocks/esp32/fw_fujinet_apple2_media.c src/blocks/esp32/fw_fujinet_apple2_sp.c src/blocks/esp32/fw_fujinet_apple2_fuji.c"
# every firmware the module can be flashed with (esp32.c lists them all)
FIRMWARES=$(ls src/blocks/esp32/*.c | grep -v -e '/esp32\.c$' -e 'fw_fujinet_apple2')
SRC="$FIRMWARES src/blocks/apple2/apple2.c src/blocks/disk2_card/disk2_card.c src/blocks/usb_power/usb_power.c
  src/chips/chips_impl.c src/graph/graph.c src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c
  src/chips/ic_models_a2.c src/analog.c src/blocks/fujinet_a2/board_data.c src/tv.c src/blocks/monitor/monitor.c src/graph/state.c src/tnfs.c src/fn_netio.c"
ok=1
for f in tests/blocks/fujinet_a2_test.c $MINE; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$(basename "$f" .c).o" "$f" 2>> "$OUT/build.log" || ok=0
done
if [ $ok = 1 ] && gcc -std=gnu11 -O2 -w $inc -o "$OUT/test" "$OUT"/*.o $SRC -lm -lpthread 2>> "$OUT/build.log" &&
   "$OUT/test" "$A800HW_A2_DISK" ${A800HW_A2_WOZ:+"$A800HW_A2_WOZ"} > "$OUT/test.out" 2>&1
then echo "PASS  apple2-fujinet   ($(tail -1 "$OUT/test.out"))"
else echo "FAIL  apple2-fujinet   (see $OUT/build.log and $OUT/test.out)"; grep -E "FAIL|not run" "$OUT/test.out" | head -8; tail -5 "$OUT/build.log"; exit 1; fi
