#!/bin/bash
# A Commodore 64 loads from the FujiNet on its serial bus (tests/blocks/fujinet_c64_test.c): the
# C64, its keyboard, the FujiNet board (hardware/fujinet-c64) with its ESP32-WROVER-E module block
# running the stock FujiNet IEC firmware, and a USB power adapter are blocks joined by links.
# The board's flash folder is made from the FujiNet firmware's own IEC flash files
# (data/webui/device_specific/BUILD_IEC), which are not in this repository: FUJINET_FW names the
# firmware checkout (default /home/user/dev/vendor/fujinet-org/fujinet-firmware). The C64 ROMs come
# from C64_ROMS (default VICE's /usr/share/vice/C64). A test without them says "not run" and fails.
cd "$(dirname "$0")/.."
FW=${FUJINET_FW:-/home/user/dev/vendor/fujinet-org/fujinet-firmware}
if [ ! -f "$FW/data/webui/device_specific/BUILD_IEC/fb64" ]; then
    echo "FAIL  fujinet-c64 not run: set FUJINET_FW to a FujiNet firmware checkout"
    exit 1
fi
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fnc64.XXXXXX")
mkdir -p "$OUT/flash"
cp "$FW"/data/webui/device_specific/BUILD_IEC/* "$OUT/flash/"
inc="-Isrc -Isrc/chips"
MINE="src/blocks/fujinet_c64/fujinet_c64.c src/blocks/esp32/fw_fujinet_iec.c src/blocks/esp32/fniec_dev.c
  src/blocks/esp32/fniec_vfs.c src/blocks/esp32/fniec_fuji.c"
SRC="src/blocks/c64/c64.c src/blocks/c64/board_data.c src/blocks/mos6510/mos6510.c
  src/blocks/mos251715/mos251715.c src/blocks/mos656x/mos656x.c src/blocks/mos8701/mos8701.c
  src/blocks/rom/rom.c src/blocks/dram41464/dram41464.c src/blocks/sram2114/sram2114.c src/blocks/ttl/ttl.c
  src/blocks/mos6526/mos6526.c src/blocks/c64_keyboard/c64_keyboard.c src/blocks/fujinet_c64/board_data.c
  src/blocks/esp32/esp32.c src/blocks/esp32/fw_fujinet_apple2.c src/blocks/esp32/fw_fujinet_apple2_media.c
  src/blocks/usb_power/usb_power.c src/tnfs.c src/fn_netio.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c src/chips/chip_record.c"
ok=1
for f in tests/blocks/fujinet_c64_test.c $MINE; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$(basename "$f" .c).o" "$f" 2>> "$OUT/build.log" || ok=0
done
if [ $ok = 1 ] && gcc -std=gnu11 -O2 -w $inc -o "$OUT/test" "$OUT"/*.o $SRC -lm -lpthread 2>> "$OUT/build.log" &&
   "$OUT/test" "$OUT/flash" > "$OUT/test.out" 2>&1
then echo "PASS  fujinet-c64   ($(tail -1 "$OUT/test.out"))"
else echo "FAIL  fujinet-c64   (see $OUT/build.log and $OUT/test.out)"; grep -E "FAIL|not run" "$OUT/test.out" | head -8; tail -5 "$OUT/build.log"; exit 1; fi
