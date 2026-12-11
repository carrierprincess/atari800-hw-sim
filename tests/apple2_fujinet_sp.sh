#!/bin/bash
# An Apple II Plus boots CONFIG from the FujiNet (FujiApple Rev1.1) over SmartPort and shows the
# FujiNet's host slots (tests/blocks/fujinet_a2_sp_test.c): the main board, the A2Pico running softSP in slot 7, the
# Disk II card in slot 6, the FujiApple on the card's DRIVE 1 header and a USB power adapter are
# blocks joined by links. softSP's code drives the Disk II card's soft switches; the FujiNet
# firmware answers on the read data line.
#
# Needs, outside the repository: the II Plus ROMs and the Disk II PROMs (tests/blocks/
# apple2_test_roms.h); the ROM image softSP links in (SOFTSP_ROM, default
# ~/dev/vendor/ProtocolConverter/src/SoftSP-Grappler_S6.bin); and the CONFIG disk the firmware's
# flash holds (A2_SP_IMAGE, default the FujiNet firmware checkout's
# ~/dev/vendor/fujinet-org/fujinet-firmware/data/webui/device_specific/BUILD_APPLE/autorun.po).
# FA2_SP_FRAMES sets the most frames the computer runs after power-on (default 600). FA2_SHOTS, if
# set, is a folder for a picture of a monitor cabled to the computer (config-hosts.ppm).
cd "$(dirname "$0")/.."
IMG=${A2_SP_IMAGE:-$HOME/dev/vendor/fujinet-org/fujinet-firmware/data/webui/device_specific/BUILD_APPLE/autorun.po}
if [ ! -f "$IMG" ]; then
    echo "FAIL  apple2-fujinet-smartport not run: no CONFIG disk at $IMG (set A2_SP_IMAGE)"
    exit 1
fi
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-a2fnsp.XXXXXX")
inc="-Isrc -Isrc/chips -Itests/blocks"
MINE="src/blocks/fujinet_a2/fujiapple.c src/blocks/esp32/fw_fujinet_apple2.c src/blocks/esp32/fw_fujinet_apple2_sp.c
  src/blocks/esp32/fw_fujinet_apple2_fuji.c src/blocks/esp32/fw_fujinet_apple2_media.c"
FIRMWARES=$(ls src/blocks/esp32/*.c | grep -v -e '/esp32\.c$')
SRC="$FIRMWARES src/blocks/esp32/esp32.c src/blocks/apple2/apple2.c src/blocks/disk2_card/disk2_card.c
  src/blocks/usb_power/usb_power.c src/blocks/fujinet_a2/fujiapple.c src/blocks/fujinet_a2/board_data.c
  src/blocks/a2pico/a2pico.c src/blocks/a2pico/board_data.c src/blocks/rp2040/rp2040.c
  src/blocks/rp2040/softsp/fw_softsp.c src/pio.c src/blocks/sn74lvc245/sn74lvc245.c src/blocks/sn74f11/sn74f11.c
  src/chips/chip_record.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim.c
  src/net_sim_state.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/analog.c
  src/tv.c src/blocks/monitor/monitor.c src/tnfs.c src/fn_netio.c"
ok=1
for f in tests/blocks/fujinet_a2_sp_test.c $MINE; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/check.o" "$f" 2>> "$OUT/build.log" || ok=0
done
mkdir -p "$OUT/chips"
if [ $ok = 1 ] &&
   gcc -std=gnu11 -O2 -w $inc -o "$OUT/test" tests/blocks/fujinet_a2_sp_test.c $SRC -lm -lpthread 2>> "$OUT/build.log" &&
   tools/softsp_firmware_data.sh "${SOFTSP_ROM:-}" "$OUT/chips" > "$OUT/fw.log" 2>&1 &&
   A2PICO_FLASH=$(ls "$OUT"/chips/w25q16jv-*.chip) "$OUT/test" "$IMG" > "$OUT/test.out" 2>&1
then echo "PASS  apple2-fujinet-smartport   ($(tail -1 "$OUT/test.out"))"
     rm -rf "$OUT"
else echo "FAIL  apple2-fujinet-smartport   (see $OUT/build.log, $OUT/fw.log and $OUT/test.out)"
     grep -E "FAIL|not run" "$OUT/test.out" 2>/dev/null | head -8; tail -5 "$OUT/build.log"; tail -3 "$OUT/fw.log" 2>/dev/null; exit 1; fi
