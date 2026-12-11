#!/bin/bash
# The FujiMesh board on the bench: two boards, each on a USB power adapter with a 915 MHz antenna,
# exchange a Meshtastic LongFast text over one air block; then the faults (antenna unplugged,
# another region, out of range, no power) must each give silence. Also the chip blocks' own
# tests, and that the board table is the generator's output from the routed KiCad board.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fujimesh.XXXXXX")
fail=0
inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
BASE="src/graph/graph.c src/graph/state.c src/rf_link.c src/usb_cdc_link.c"
CHIPS="src/blocks/e22_900m22s/e22_900m22s.c src/blocks/l76k/l76k.c src/blocks/ldo_sot23/ldo_sot23.c
  src/blocks/mcp73831/mcp73831.c src/blocks/m24c02/m24c02.c"
OWN="src/blocks/fujimesh/fujimesh.c src/blocks/air/air.c src/blocks/antenna/antenna.c src/blocks/usb_power/usb_power.c
  src/blocks/gnss_antenna/gnss_antenna.c src/blocks/sky/sky.c src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c
  src/rf_link.c $CHIPS"
SRC="$BASE $CHIPS src/blocks/fujimesh/fujimesh.c src/blocks/fujimesh/board_data.c src/blocks/air/air.c
  src/blocks/antenna/antenna.c src/blocks/usb_power/usb_power.c src/net_sim.c src/chips/ic_models.c
  src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c
  src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_kim1.c src/blocks/esp32s3/fw_fujinet_2600.c src/blocks/esp32s3/fw_fujimesh.c
  src/blocks/esp32s3/meshtastic.c src/tnfs.c src/fn_netio.c"

if ! { for f in $OWN tests/blocks/fujimesh_test.c; do gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -fsyntax-only "$f" || exit 1; done &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/fujimesh_test" tests/blocks/fujimesh_test.c $SRC -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi

if python3 -I tools/gen_board_from_kicad.py hardware/fujimesh/fujimesh.kicad_pcb bd_fujimesh --title "FUJIMESH REV 0.1" \
       --ref-prefix FM_ 2>/dev/null | cmp -s - src/blocks/fujimesh/board_data.c
then echo "PASS  board-table   (src/blocks/fujimesh/board_data.c is the generator's output)"
else echo "FAIL  board-table   (src/blocks/fujimesh/board_data.c differs from the generator's output)"; fail=$((fail + 1)); fi

for t in e22_900m22s gnss meshtastic m24c02; do
    srcs="tests/blocks/${t}_test.c $BASE"
    case $t in
        e22_900m22s) srcs="$srcs src/blocks/e22_900m22s/e22_900m22s.c" ;;
        gnss) srcs="$srcs src/blocks/l76k/l76k.c src/blocks/gnss_antenna/gnss_antenna.c src/blocks/sky/sky.c" ;;
        meshtastic) srcs="tests/blocks/meshtastic_test.c src/blocks/esp32s3/meshtastic.c" ;;
        m24c02) srcs="$srcs src/blocks/m24c02/m24c02.c" ;;
    esac
    if gcc -std=c11 -O2 -Wall -Wextra -Werror -Isrc -o "$OUT/$t" $srcs -lm > "$OUT/$t.build" 2>&1 && timeout 600 "$OUT/$t" > "$OUT/$t.out" 2>&1
    then echo "PASS  $t   ($(tail -1 "$OUT/$t.out"))"
    else echo "FAIL  $t   (see $OUT/$t.build and $OUT/$t.out)"; fail=$((fail + 1)); fi
done

if timeout 1800 "$OUT/fujimesh_test" > "$OUT/fujimesh.out" 2>&1
then echo "PASS  two-boards   ($(tail -1 "$OUT/fujimesh.out"))"
else echo "FAIL  two-boards   (see $OUT/fujimesh.out)"; fail=$((fail + 1)); fi
exit $fail
