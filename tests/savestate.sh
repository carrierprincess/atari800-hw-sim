#!/bin/bash
# Bench states (src/graph/state.h): the state code's own test, a memory chip's state, and the
# save state proof (tests/blocks/savestate_proof.h) on each machine: run, save the whole bench,
# run on recording the program counter and picture, then load the file into a fresh process, into
# the same bench and into a power-cycled bench, and run again: every frame must match. An older
# format must be refused. The machines use real ROMs and disks, never made up; each is found as
# its own test says (defaults in the research folder; the 5200's BIOS and cc65 sample cartridge in
# ~/.cache/fujibench/a5200, the cartridge from tools/a5200_cc65_carts.sh), and a
# test without them fails.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-state.XXXXXX")
export SAVESTATE_DIR="$OUT"
inc="-Isrc -Isrc/chips -Iroms -Ithird_party -Ifirmware/cart -Itests/blocks"
fail=0
run() { # name, test source, sources
    local name=$1
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$name.o" "$2" 2> "$OUT/$name.log" &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/$name" "$OUT/$name.o" $3 -lm -lpthread 2>> "$OUT/$name.log" &&
       (cd "$OUT" && "./$name") > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(grep -m1 'frames in\|^ok' "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; fail=$((fail + 1)); fi
}
STATE="src/graph/graph.c src/graph/state.c"
run state tests/blocks/state_test.c "$STATE"
run memchip tests/blocks/savestate_memchip_test.c "src/blocks/memchip/memchip.c src/chips/memchip.c
  src/chips/memparts.c src/chips/chip_record.c $STATE"
MACHINE_SRC=$(sed -n '/^MACHINE_SRC="/,/"$/p' tests/units.sh | tr -d '"' | sed 's/^MACHINE_SRC=//')
run atari800xl-810 tests/blocks/savestate_atari_test.c "$(echo $MACHINE_SRC | tr ' ' '\n' | grep -v 'src/graph/state.c\|src/net_sim_state.c' | tr '\n' ' ')
  src/blocks/atari810/atari810.c src/tv.c src/blocks/monitor/monitor.c src/chips/chip_record.c src/net_sim_state.c src/graph/state.c"
run apple2-disk2 tests/blocks/savestate_apple2_test.c "src/blocks/apple2/apple2.c src/blocks/disk2_card/disk2_card.c
  src/blocks/disk2_drive/disk2_drive.c src/flux.c src/chips/chips_impl.c src/tv.c src/blocks/monitor/monitor.c $STATE"
run atari2600 tests/blocks/savestate_2600_test.c "src/blocks/atari2600/atari2600.c src/blocks/atari2600/board_data.c
  src/blocks/mos6507/mos6507.c src/blocks/mos6532/mos6532.c src/blocks/atari_tia/atari_tia.c src/blocks/cd4050/cd4050.c
  src/blocks/atari2600_cart/atari2600_cart.c src/chips/tia.c src/chips/riot6532.c src/blocks/monitor/monitor.c src/tv.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c
  src/net_sim_state.c $STATE"
C64_SRC=$(sed -n '/^C64_SRC="/,/"$/p' tests/c64.sh | tr -d '"' | sed 's/^C64_SRC=//')
run c64 tests/blocks/savestate_c64_test.c "$C64_SRC src/tv.c src/blocks/monitor/monitor.c"
run atari5200 tests/blocks/savestate_5200_test.c "src/blocks/atari5200/atari5200.c src/blocks/sally/sally.c
  src/blocks/antic/antic.c src/blocks/gtia/gtia.c src/blocks/pokey/pokey.c src/chips/antic.c src/chips/gtia.c
  src/chips/pokey.c src/chips/chips_impl.c src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/memparts.c
  src/chips/chip_record.c src/blocks/cx52/cx52.c src/a5200_cable.c src/blocks/atari5200_cart/atari5200_cart.c
  src/blocks/monitor/monitor.c src/tv.c $STATE"
KIM_SRC=$(sed -n '/^SRC="/,/"$/p' tests/kim1.sh | tr -d '"' | sed 's/^SRC=//')
run kim1 tests/blocks/savestate_kim1_test.c "$KIM_SRC"
# The 2600 with the FujiNet 2600 cartridge: its RP2354A is programmed from the FujiNet firmware
# checkout (FN2600_FW, as tests/atari2600.sh has it) into a chip record in the test's own folder;
# the game case boots kibalchish (VCS_ROMS, as tests/atari2600.sh has it) from the SD folder.
FN_FW=${FN2600_FW:-/home/user/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware}
FN_GAME=${VCS_ROMS:-/home/user/dev/research/references/atari2600/roms}/kibalchish/kibalchish_NTSC.bin
FN_SRC="$(sed -n '/^VCS_SRC="/,/"$/p' tests/atari2600.sh | tr -d '"' | sed 's/^VCS_SRC=//')
  src/blocks/fujinet2600/fujinet2600.c src/blocks/rp2350/rp2350.c src/blocks/rp2350/fujisid/fw_fujisid.c firmware/fujisid/slightsid.c firmware/fujisid/litesid.c src/chips/mos6581_waves.c src/blocks/rp2350/fn2600/fw_fn2600.c
  src/blocks/rp2350/fn2600/display.c src/blocks/rp2350/fn2600/vcs_render.c src/chips/chip_record.c
  src/blocks/rp2350/coleco/fw_fujicoleco.c src/blocks/rp2350/coleco/colmap.c src/blocks/rp2350/common/fujibus.c
  src/blocks/rp2350/common/fuji_cfg.c src/blocks/rp2350/kim1card/fw_kim1card.c src/blocks/rp2350/fn5200/fw_fn5200.c
  src/blocks/rp2350/fn5200/a52map.c src/blocks/rp2350/fn5200/a52map_db.c src/blocks/rp2350/fn5200/fuji_load.c
  src/blocks/rp2350/fn5200/fuji_crc.c src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_2600.c src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c
  src/blocks/esp32s3/fw_fujinet_kim1.c src/usb_cdc_link.c src/tnfs.c src/fn_netio.c"
mkdir -p "$OUT/fn2600_chips" "$OUT/fn2600_sd" "$OUT/fn2600_sd_game"
if tools/fn2600_firmware_data.sh "$FN_FW" "$OUT/fn2600_chips" > "$OUT/fn2600_chip.log" 2>&1 && cp "$FN_GAME" "$OUT/fn2600_sd_game/"; then
    export FN2600_U1=$(ls "$OUT"/fn2600_chips/rp2354a-*.chip)
    FN2600_SD="$OUT/fn2600_sd" FN2600_PROOF=config run fujinet2600-config tests/blocks/savestate_fn2600_test.c "$FN_SRC"
    FN2600_SD="$OUT/fn2600_sd_game" FN2600_PROOF=game run fujinet2600-game tests/blocks/savestate_fn2600_test.c "$FN_SRC"
else echo "FAIL  fujinet2600   (no chip record or game: see $OUT/fn2600_chip.log; FN2600_FW $FN_FW, game $FN_GAME)"; fail=$((fail + 1)); fi
# The 5200 with the FujiNet 5200 cartridge: its flash from the FujiNet firmware checkout
# (tools/fn5200_firmware_data.sh, FN5200_FW), the BIOS from A5200_BIOS as the 5200's own proof
# has it; the game case starts Ballblazer (BB_IMAGE, default ~/.cache/fujibench/ballblazer) from
# the SD folder, its server key pointing at a port nothing listens on.
A52_BIOS=${A5200_BIOS:-$HOME/.cache/fujibench/a5200/altirra_5200_os.rom}
BB_IMG=${BB_IMAGE:-$HOME/.cache/fujibench/ballblazer/Ballblazer.a52}
FN52_SRC=$(echo "$FN_SRC src/blocks/fujinet5200/fujinet5200.c src/blocks/atari5200/atari5200.c src/blocks/sally/sally.c
  src/blocks/antic/antic.c src/blocks/gtia/gtia.c src/blocks/pokey/pokey.c src/chips/antic.c src/chips/gtia.c
  src/chips/pokey.c src/chips/chips_impl.c src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/memparts.c
  src/blocks/cx52/cx52.c src/a5200_cable.c" | tr ' \n' '\n\n' | awk 'NF && !seen[$0]++' | tr '\n' ' ')
mkdir -p "$OUT/fn5200_sd" "$OUT/fn5200_sd_game/FujiNet"
if tools/fn5200_firmware_data.sh "${FN5200_FW:-}" "$OUT/fn5200_flash.bin" > "$OUT/fn5200_flash.log" 2>&1 &&
   cp "$BB_IMG" "$OUT/fn5200_sd_game/Ballblazer.a52" && printf 'ROXXI' > "$OUT/fn5200_sd_game/FujiNet/00010100.key" &&
   printf 'TCP://127.0.0.1:9/' > "$OUT/fn5200_sd_game/FujiNet/0001012b.key"; then
    export FN5200_FLASH="$OUT/fn5200_flash.bin" A5200_BIOS="$A52_BIOS"
    FN5200_SD="$OUT/fn5200_sd" FN5200_PROOF=config run fujinet5200-config tests/blocks/savestate_fn5200_test.c "$FN52_SRC"
    FN5200_SD="$OUT/fn5200_sd_game" FN5200_PROOF=game run fujinet5200-game tests/blocks/savestate_fn5200_test.c "$FN52_SRC"
else echo "FAIL  fujinet5200   (no flash or game: see $OUT/fn5200_flash.log; game $BB_IMG)"; fail=$((fail + 1)); fi
# The KIM-1 with the FujiNet for the KIM-1 at both connectors and the KIM-1's supply on its J5,
# saved while the FujiNet sends sum.prg (our own, tests/fujinet_kim1/sum.s) as paper tape over the
# teletype, and again while it plays sum.prg as a cassette into the monitor's LOAD; the card runs
# its firmware (the loader built and put in a flash file as tests/fujinet_kim1.sh does). The 6530 dumps as the
# KIM-1's own proof finds them; ca65 and ld65 are needed.
FNK_RP=$(sed -n '/^RP_SRC="/,/"$/p' tests/fujinet_kim1.sh | tr -d '"' | sed 's/^RP_SRC=//')
FNK_SRC=$(sed -n '/^SRC="/,/"$/p' tests/fujinet_kim1.sh | tr -d '"' | sed 's/^SRC=//')
FNK_SRC=${FNK_SRC//\$RP_SRC/$FNK_RP}
mkdir -p "$OUT/fnk_sd"
if { ca65 -o "$OUT/fnk_sum.o" tests/fujinet_kim1/sum.s && ld65 -C tests/fujinet_kim1/prg.cfg -o "$OUT/fnk_sd/sum.prg" "$OUT/fnk_sum.o" &&
     ca65 -o "$OUT/fnk_loader.o" src/blocks/rp2350/kim1card/loader.s &&
     ld65 -C src/blocks/rp2350/kim1card/loader.cfg -o "$OUT/fnk_loader.bin" "$OUT/fnk_loader.o" &&
     python3 -I tools/kim1card_flash.py "$OUT/fnk_loader.bin" "$OUT/fnk_card.bin"; } > "$OUT/fnk_asm.log" 2>&1; then
    FNK_SD="$OUT/fnk_sd" FNK_CARD="$OUT/fnk_card.bin" run fujinet-kim1 tests/blocks/savestate_fnkim1_test.c "$FNK_SRC"
    FNK_PROOF=cassette FNK_SD="$OUT/fnk_sd" FNK_CARD="$OUT/fnk_card.bin" run fujinet-kim1-cassette \
        tests/blocks/savestate_fnkim1_test.c "$FNK_SRC"
else echo "FAIL  fujinet-kim1   (the test program or the card's loader did not build: see $OUT/fnk_asm.log)"; fail=$((fail + 1)); fi
[ $fail = 0 ] && rm -rf "$OUT"
exit $((fail > 0))
