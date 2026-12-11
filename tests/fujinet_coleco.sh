#!/bin/bash
# The FujiNet-ColecoVision cartridge and its parts: the W25Q16JV serial flash on a QSPI link, and
# the RP2350A booting the cartridge's firmware from it.
#
# Needs, outside the repository: the FujiNet firmware checkout's pico/coleco/firmware folder
# (FNCOLECO_FW, default ~/dev/vendor/fujinet-org/fujinet-firmware/pico/coleco/firmware), whose
# baked CONFIG tools/fncoleco_firmware_data.sh writes into a W25Q16JV record.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fncoleco.XXXXXX")
inc="-Isrc -Isrc/chips"
fail=0

if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/w25q16_test" tests/blocks/w25q16_test.c \
       src/blocks/w25q16/w25q16.c src/qspi_link.c src/graph/graph.c src/chips/chip_record.c > "$OUT/w25q16.log" 2>&1 &&
   "$OUT/w25q16_test" >> "$OUT/w25q16.log" 2>&1
then echo "PASS  w25q16   ($(tail -1 "$OUT/w25q16.log"))"
else echo "FAIL  w25q16   (see $OUT/w25q16.log)"; fail=$((fail + 1)); fi

if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/lvc_test" tests/blocks/lvc_test.c \
       src/blocks/lvc1g/lvc1g.c src/blocks/sn74lvc245/sn74lvc245.c src/graph/graph.c -lm > "$OUT/lvc.log" 2>&1 &&
   "$OUT/lvc_test" >> "$OUT/lvc.log" 2>&1
then echo "PASS  lvc   ($(tail -1 "$OUT/lvc.log"))"
else echo "FAIL  lvc   (see $OUT/lvc.log)"; fail=$((fail + 1)); fi

# the board's table in src/ is what the generator makes of the FujiNet project's Rev0 board
# (FNCOLECO_HW, default ~/dev/vendor/fujinet-org/fujinet-hardware), below the source comment
HW=${FNCOLECO_HW:-$HOME/dev/vendor/fujinet-org/fujinet-hardware}
if python3 -I tools/gen_board_from_kicad.py "$HW/ColecoVision/FujiNet-ColecoVision-Rev0/FujiNet-ColecoVision-Rev0.kicad_pcb" \
       bd_fujinet_coleco --title "FUJINET-COLECOVISION REV0" --ref-prefix FNC_ > "$OUT/board_data.c" 2> "$OUT/board.log" &&
   cmp -s <(sed -n '/^#include/,$p' "$OUT/board_data.c") <(sed -n '/^#include/,$p' src/blocks/fujinet_coleco/board_data.c)
then echo "PASS  board-table fujinet-coleco"
else echo "FAIL  board-table fujinet-coleco   (src/blocks/fujinet_coleco/board_data.c differs from the generator's)"; fail=$((fail + 1)); fi

RP_SRC="src/blocks/rp2350/rp2350.c src/blocks/rp2350/fujisid/fw_fujisid.c firmware/fujisid/slightsid.c firmware/fujisid/litesid.c src/chips/mos6581_waves.c src/blocks/rp2350/coleco/fw_fujicoleco.c src/blocks/rp2350/coleco/colmap.c
  src/blocks/rp2350/common/fujibus.c src/blocks/rp2350/common/fuji_cfg.c src/blocks/rp2350/fn2600/fw_fn2600.c src/blocks/rp2350/kim1card/fw_kim1card.c
  src/blocks/rp2350/fn5200/fw_fn5200.c src/blocks/rp2350/fn5200/a52map.c src/blocks/rp2350/fn5200/a52map_db.c src/blocks/rp2350/fn5200/fuji_load.c src/blocks/rp2350/fn5200/fuji_crc.c
  src/blocks/rp2350/fn2600/display.c src/blocks/rp2350/fn2600/vcs_render.c src/blocks/w25q16/w25q16.c src/qspi_link.c
  src/graph/graph.c src/chips/chip_record.c"
mkdir -p "$OUT/chips"
if tools/fncoleco_firmware_data.sh "${FNCOLECO_FW:-}" "$OUT/chips" > "$OUT/rpc.log" 2>&1 &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/rpc_test" tests/blocks/rp2350_coleco_test.c $RP_SRC src/graph/state.c -lm >> "$OUT/rpc.log" 2>&1 &&
   FNCOLECO_FLASH=$(ls "$OUT"/chips/w25q16jv-*.chip) timeout 300 "$OUT/rpc_test" >> "$OUT/rpc.log" 2>&1
then echo "PASS  rp2350-coleco   ($(grep '^fncoleco_chip' "$OUT/rpc.log" | sed 's/, record .*//'); $(tail -1 "$OUT/rpc.log"))"
else echo "FAIL  rp2350-coleco   (see $OUT/rpc.log)"; fail=$((fail + 1)); fi

# the cartridge in a ColecoVision: the console's BIOS starts the cartridge's CONFIG
# (COLECO_BIOS, default /home/user/dev/research/references/coleco/roms/coleco/313_10031-4005_73108a.u2)
BIOS=${COLECO_BIOS:-/home/user/dev/research/references/coleco/roms/coleco/313_10031-4005_73108a.u2}
CV_SRC="src/blocks/colecovision/colecovision.c src/blocks/colecovision/board_data.c src/blocks/z80/z80.c
  src/chips/z80_impl.c src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/memparts.c src/blocks/sram2114/sram2114.c
  src/blocks/sn74138/sn74138.c src/blocks/sn7405/sn7405.c src/blocks/sn7474/sn7474.c src/blocks/sn74541/sn74541.c
  src/blocks/ttl7400/ttl7400.c src/blocks/ttl/ttl.c src/blocks/tms9928a/tms9928a.c src/chips/tms9928a.c
  src/blocks/dram4116/dram4116.c src/blocks/sn76489/sn76489.c src/chips/sn76489.c src/blocks/monitor/monitor.c src/tv.c
  src/png_out.c src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c
  src/graph/state.c"
FNC_SRC="src/blocks/fujinet_coleco/fujinet_coleco.c src/blocks/fujinet_coleco/board_data.c src/blocks/sn74lvc245/sn74lvc245.c
  src/blocks/lvc1g/lvc1g.c src/blocks/coleco_controller/coleco_controller.c src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_2600.c src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c src/blocks/esp32s3/fw_fujinet_kim1.c
  src/usb_cdc_link.c src/tnfs.c src/fn_netio.c"
if [ -f "$BIOS" ] && [ -n "$(ls "$OUT"/chips/w25q16jv-*.chip 2>/dev/null)" ] &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -Itests/blocks -c -o "$OUT/fnc.o" tests/blocks/fujinet_coleco_test.c > "$OUT/fnc.log" 2>&1 &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/fncb.o" src/blocks/fujinet_coleco/fujinet_coleco.c >> "$OUT/fnc.log" 2>&1 &&
   gcc -std=gnu11 -O2 -w $inc -o "$OUT/fnc_test" "$OUT/fnc.o" $CV_SRC $FNC_SRC $RP_SRC -lm -lpthread >> "$OUT/fnc.log" 2>&1 &&
   CV_BIOS="$BIOS" FNC_FLASH=$(ls "$OUT"/chips/w25q16jv-*.chip) CV_FRAMES=40 "$OUT/fnc_test" > "$OUT/fnc.out" 2>&1
then echo "PASS  fujinet-coleco-boot   ($(grep '^cartridge' "$OUT/fnc.out"); $(grep '^ran' "$OUT/fnc.out"))"
else echo "FAIL  fujinet-coleco-boot   (see $OUT/fnc.log and $OUT/fnc.out)"; fail=$((fail + 1)); fi

[ $fail = 0 ] && rm -rf "$OUT"
exit $fail
