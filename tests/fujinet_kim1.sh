#!/bin/bash
# The FujiNet for the KIM-1 as the KIM-1's teletype: on the bench, cabled to a KIM-1 block, and
# checked against MAME's kim1 fed the same paper tape.
#
# Needs, outside the repository (the 6530 mask ROMs are MOS's and never ship with fujibench):
#   KIM1_ROMS   folder holding 6530-002.bin and 6530-003.bin (default
#               /home/user/dev/research/references/kim1/roms-zimmers); or KIM1_U2_ROM and KIM1_U3_ROM
#   MAME        the referee, MAME with its kim1 driver (default: mame on the PATH)
#   ca65, ld65  to build the test program (tests/fujinet_kim1/sum.s, our own)
# Without the ROMs, the referee or the assembler a check cannot run, and that is reported as a
# failure.
cd "$(dirname "$0")/.."
REPO=$PWD
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fnkim1.XXXXXX")
ROMS=${KIM1_ROMS:-/home/user/dev/research/references/kim1/roms-zimmers}
U2=${KIM1_U2_ROM:-$ROMS/6530-002.bin}
U3=${KIM1_U3_ROM:-$ROMS/6530-003.bin}
MAME=${MAME:-mame}
fail=0
SRC="src/blocks/kim1/kim1.c src/blocks/kim1/board_data.c
  src/blocks/mos6502/mos6502.c src/blocks/mos6530/mos6530.c src/blocks/sn74145/sn74145.c
  src/blocks/sram6102/sram6102.c src/blocks/sn74125/sn74125.c src/blocks/ttl7400/ttl7400.c
  src/blocks/ne556/ne556.c src/chips/riot6530.c src/chips/riot6532.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c
  src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_kim1.c src/blocks/esp32s3/fw_fujinet_2600.c src/usb_cdc_link.c
  src/blocks/fujinet_kim1/fujinet_kim1.c src/blocks/fujinet_kim1/board_data.c src/tnfs.c src/fn_netio.c"
OWN="tests/blocks/fujinet_kim1_test.c src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_kim1.c
  src/blocks/fujinet_kim1/fujinet_kim1.c"
inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
if ! { for f in $OWN; do gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -fsyntax-only "$f" || exit 1; done &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/fnk_test" tests/blocks/fujinet_kim1_test.c $SRC -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi
# the board table is the generator's output
if python3 -I tools/gen_board_from_kicad.py hardware/fujinet-kim1/fujinet-kim1.kicad_pcb bd_fujinet_kim1 \
       --title "FUJINET KIM-1" --ref-prefix FNK_ --net-prefix 'FNK$' 2> /dev/null | cmp -s - src/blocks/fujinet_kim1/board_data.c
then echo "PASS  board-table   (src/blocks/fujinet_kim1/board_data.c is generated from hardware/fujinet-kim1/fujinet-kim1.kicad_pcb)"
else echo "FAIL  board-table   (src/blocks/fujinet_kim1/board_data.c differs from the KiCad board's table)"; fail=$((fail + 1)); fi

# the program: our own, on the FujiNet's SD card
mkdir -p "$OUT/sd"
if ! { ca65 -o "$OUT/sum.o" tests/fujinet_kim1/sum.s && ld65 -C tests/fujinet_kim1/prg.cfg -o "$OUT/sd/sum.prg" "$OUT/sum.o"; } > "$OUT/asm.log" 2>&1; then
    echo "FAIL  assemble   (see $OUT/asm.log)"; exit 1
fi
run() { KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" FNK_SD="$OUT/sd" timeout 600 "$OUT/fnk_test" "$@"; }

if [ ! -f "$U2" ] || [ ! -f "$U3" ]; then
    echo "FAIL  tty-load   (not run: no 6530 ROM files at $U2 and $U3)"; fail=$((fail + 1))
    echo "FAIL  tty-mame   (not run: no ROM files)"; fail=$((fail + 1))
    echo "FAIL  unplugged   (not run: no ROM files)"; fail=$((fail + 1))
    echo "FAIL  tty-jumper-off   (not run: no ROM files)"; fail=$((fail + 1))
    exit $fail
fi

# from cold: RS, the FujiNet knocks with RUBOUT until "KIM", loads sum.prg with "L", starts it
if FNK_LOAD="sum.prg 0200" FNK_EXPECT="SUM=48" FNK_OUT="$OUT/ours.txt" FNK_TYPED="$OUT/typed.bin" run > "$OUT/load.out" 2>&1
then echo "PASS  tty-load   ($(grep '^load:' "$OUT/load.out"); $(grep 'real 1 MHz' "$OUT/load.out"))"
else echo "FAIL  tty-load   (see $OUT/load.out)"; fail=$((fail + 1)); fi

# MAME's kim1, its TTY switch on and a null modem on its serial line, typed the same bytes
mkdir -p "$OUT/roms/kim1" "$OUT/cfg"
ln -s "$(realpath "$U2")" "$OUT/roms/kim1/6530-002.u2"
ln -s "$(realpath "$U3")" "$OUT/roms/kim1/6530-003.u3"
cat > "$OUT/cfg/kim1.cfg" <<'EOF'
<?xml version="1.0"?>
<mameconfig version="10">
    <system name="kim1">
        <input>
            <port tag=":ROW3" type="KEYBOARD" mask="1" defvalue="1" value="0" toggle="yes" />
            <port tag=":rs232:null_modem:RS232_TXBAUD" type="CONFIG" mask="255" defvalue="7" value="5" />
            <port tag=":rs232:null_modem:RS232_RXBAUD" type="CONFIG" mask="255" defvalue="7" value="5" />
            <port tag=":rs232:null_modem:RS232_STOPBITS" type="CONFIG" mask="255" defvalue="1" value="3" />
        </input>
    </system>
</mameconfig>
EOF
PORT=$((20000 + RANDOM % 20000))
if [ -s "$OUT/typed.bin" ] && command -v "$MAME" > /dev/null; then
    python3 -I tests/fujinet_kim1_feeder.py "$PORT" "$OUT/typed.bin" "$OUT/mame.out" "$OUT/done" > "$OUT/feeder.log" 2>&1 &
    feeder=$!
    sleep 0.5
    (cd "$OUT" && FNK_DONE="$OUT/done" FNK_RAM="$OUT/mame-ram.txt" timeout 300 "$MAME" kim1 -rompath "$OUT/roms" \
        -cfg_directory "$OUT/cfg" -nvram_directory "$OUT/nv" -video none -sound none -nothrottle -skip_gameinfo -noplugins \
        -rs232 null_modem -bitb "socket.127.0.0.1:$PORT" -autoboot_script "$REPO/tests/fujinet_kim1_referee.lua") > "$OUT/mame.log" 2>&1
    wait "$feeder"
fi
if [ -f "$OUT/mame.out" ] && [ -f "$OUT/mame-ram.txt" ] &&
   python3 -I tests/fujinet_kim1_compare.py "$OUT/ours.txt" "$OUT/mame.out" "$OUT/mame-ram.txt" "$OUT/sd/sum.prg" > "$OUT/mame.cmp" 2>&1
then echo "PASS  tty-mame   ($(tail -1 "$OUT/mame.cmp"); MAME $("$MAME" -version 2>/dev/null))"
else echo "FAIL  tty-mame   (see $OUT/mame.cmp, $OUT/mame.log and $OUT/feeder.log)"; fail=$((fail + 1)); fi

# the cable out: the FujiNet has no supply, and the KIM-1's DECODE ENABLE floats (no monitor)
if FNK_FAULT=unplugged FNK_EXPECT=none FNK_SECONDS=2 run > "$OUT/unplugged.out" 2>&1
then echo "PASS  unplugged   ($(grep '^FujiNet .*display' "$OUT/unplugged.out"))"
else echo "FAIL  unplugged   (see $OUT/unplugged.out)"; fail=$((fail + 1)); fi

# JP2 (KB/TTY) open: the monitor runs the keypad and display; the RUBOUTs get no "KIM"
if FNK_FAULT=tty-off FNK_EXPECT=none FNK_SECONDS=2 run > "$OUT/ttyoff.out" 2>&1
then echo "PASS  tty-jumper-off   ($(grep '^FujiNet .*display' "$OUT/ttyoff.out"))"
else echo "FAIL  tty-jumper-off   (see $OUT/ttyoff.out)"; fail=$((fail + 1)); fi
# The expansion card's eMMC alone on its bus: identification, EXT_CSD, bus width, block reads and
# writes, CRC errors, erase, a power cycle
if gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc -o "$OUT/emmc_test" tests/blocks/emmc_test.c src/blocks/emmc/emmc.c \
       src/emmc_link.c src/graph/graph.c > "$OUT/emmc.log" 2>&1 && timeout 60 "$OUT/emmc_test" >> "$OUT/emmc.log" 2>&1
then echo "PASS  emmc   ($(grep '^eMMC:' "$OUT/emmc.log"))"
else echo "FAIL  emmc   (see $OUT/emmc.log)"; fail=$((fail + 1)); fi

exit $fail
