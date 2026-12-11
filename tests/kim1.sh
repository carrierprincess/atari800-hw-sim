#!/bin/bash
# The KIM-1's tests: its board of chip blocks, driven from its own keypad, checked against MAME;
# its cassette interface, with tapes passed both ways between it and MAME.
#
# Needs, outside the repository (the 6530 mask ROMs are MOS's and never ship with fujibench):
#   KIM1_ROMS   folder holding 6530-002.bin and 6530-003.bin (default
#               /home/user/dev/research/references/kim1/roms-zimmers; hashes in the README there);
#               or KIM1_U2_ROM and KIM1_U3_ROM naming the two files
#   MAME        the referee, MAME with its kim1 driver (default: mame on the PATH)
#   KIM1_SHOTS  where the display's picture goes (default /home/user/dev/temp/fuji-kim1)
# Without the ROMs or the referee a check cannot run, and that is reported as a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-kim1.XXXXXX")
ROMS=${KIM1_ROMS:-/home/user/dev/research/references/kim1/roms-zimmers}
U2=${KIM1_U2_ROM:-$ROMS/6530-002.bin}
U3=${KIM1_U3_ROM:-$ROMS/6530-003.bin}
MAME=${MAME:-mame}
SHOTS=${KIM1_SHOTS:-/home/user/dev/temp/fuji-kim1}
mkdir -p "$SHOTS"
fail=0
SRC="src/blocks/kim1/kim1.c src/blocks/kim1/board_data.c src/blocks/kim1_hookup/kim1_hookup.c src/blocks/kim1_supply/kim1_supply.c
  src/blocks/mos6502/mos6502.c src/blocks/mos6530/mos6530.c src/blocks/sn74145/sn74145.c
  src/blocks/sram6102/sram6102.c src/blocks/sn74125/sn74125.c src/blocks/ttl7400/ttl7400.c
  src/blocks/ne556/ne556.c src/blocks/lm565/lm565.c src/blocks/lm311/lm311.c src/blocks/cassette_deck/cassette_deck.c
  src/analog.c src/chips/riot6530.c src/chips/riot6532.c src/png_out.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c"
OWN="tests/blocks/kim1_test.c src/blocks/kim1/kim1.c src/blocks/kim1_hookup/kim1_hookup.c src/blocks/kim1_supply/kim1_supply.c src/blocks/mos6502/mos6502.c
  src/blocks/mos6530/mos6530.c src/blocks/sn74145/sn74145.c src/blocks/sram6102/sram6102.c src/blocks/sn74125/sn74125.c
  src/blocks/ttl7400/ttl7400.c src/blocks/ne556/ne556.c src/chips/riot6530.c tests/blocks/kim1_tape_test.c
  src/blocks/lm565/lm565.c src/blocks/lm311/lm311.c src/blocks/cassette_deck/cassette_deck.c"
inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
if ! { for f in $OWN; do gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -fsyntax-only "$f" || exit 1; done &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/kim1_test" tests/blocks/kim1_test.c $SRC -lm -lpthread &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/kim1_tape_test" tests/blocks/kim1_tape_test.c $SRC -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi

# the program typed in: 25 + 5 x 7 into 0010, then the monitor shows 0010 and what it holds
#   0200 D8 CLD; 18 CLC; A9 25 LDA #$25; A2 05 LDX #$05; 69 07 ADC #$07; CA DEX; D0 FB BNE 0206
#   020B 85 10 STA $10; A9 00 85 FB; A9 10 85 FA (POINTH, POINTL = 00 10); 4C 4F 1C JMP START
PROG="D8 18 A9 25 A2 05 69 07 CA D0 FB 85 10 A9 00 85 FB A9 10 85 FA 4C 4F 1C"
KEYS="AD 0 2 0 0 DA"
for b in $PROG; do KEYS="$KEYS ${b:0:1} ${b:1:1} +"; done
KEYS="$KEYS AD 0 2 0 0 GO"

if [ ! -f "$U2" ] || [ ! -f "$U3" ]; then
    echo "FAIL  monitor   (not run: no 6530 ROM files at $U2 and $U3)"; fail=$((fail + 1))
    echo "FAIL  program-mame   (not run: no ROM files)"; fail=$((fail + 1))
else
    KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_KEYS="$KEYS" KIM1_OUT="$OUT/ours-open.txt" KIM1_BOX=open \
       "$OUT/kim1_test" > "$OUT/program-open.out" 2>&1 & popen=$!
    if KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_KEYS="$KEYS" KIM1_OUT="$OUT/ours.txt" KIM1_FACE="$SHOTS/kim1-face.png" \
       "$OUT/kim1_test" > "$OUT/program.out" 2>&1
    then echo "PASS  monitor   ($(grep 'after reset' "$OUT/program.out"); $(grep 'real 1 MHz' "$OUT/program.out"))"
    else echo "FAIL  monitor   (see $OUT/program.out)"; fail=$((fail + 1)); fi
    # the same keys with the box open: the same display and RAM at the end
    if wait $popen && cmp -s "$OUT/ours.txt" "$OUT/ours-open.txt"
    then echo "PASS  monitor-open   (box open: the same display and RAM; $(grep -o 'ran .*' "$OUT/program-open.out"))"
    else echo "FAIL  monitor-open   (see $OUT/program-open.out)"; fail=$((fail + 1)); fi
    # MAME wants the ROMs under its own names, in a folder named for the driver. MAME resets the
    # machine as it starts, so its sequence has no RS (pressing RS there loses the next keys).
    mkdir -p "$OUT/roms/kim1"
    ln -s "$(realpath "$U2")" "$OUT/roms/kim1/6530-002.u2"
    ln -s "$(realpath "$U3")" "$OUT/roms/kim1/6530-003.u3"
    if command -v "$MAME" > /dev/null &&
       KIM_KEYS="$KEYS" KIM_OUT="$OUT/mame.txt" timeout 300 "$MAME" kim1 -rompath "$OUT/roms" -video none -sound none \
           -nothrottle -skip_gameinfo -noplugins -autoboot_script tests/kim1_referee.lua > "$OUT/mame.log" 2>&1 &&
       [ -f "$OUT/mame.txt" ] && [ -f "$OUT/ours.txt" ] &&
       python3 -I tests/kim1_compare.py "$OUT/ours.txt" "$OUT/mame.txt" > "$OUT/program.cmp" 2>&1
    then echo "PASS  program-mame   ($(tail -1 "$OUT/program.cmp"); MAME $("$MAME" -version 2>/dev/null))"
    else echo "FAIL  program-mame   (see $OUT/program.cmp and $OUT/mame.log)"; fail=$((fail + 1)); fi
fi

# The cassette interface (manual chapter 2 and Appendix E), through the board's own 565 and 311
# stages and a cassette recorder on AUDIO OUT HIGH and AUDIO IN. Each run takes a few minutes, so
# they go side by side: first a DUMP and LOAD of 16 bytes here (its tape saved as a WAV) while
# MAME's kim1 dumps the same bytes to its own WAV; then each machine loads the other's tape, and
# the board is loaded with VR1 turned far off its factory center, C13 (the VCO capacitor) open,
# and no +12 V on A-N, each of which must fail to load. Measured: tapes load with VR1 from 1800 to
# 3200 ohms and not at 1700 or below, or 3500 or above (factory setting 2490).
TBYTES=3C0B5279E0AFB65D84F31A212817FE85
tape() { env KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_TAPE_BYTES=$TBYTES "$@"; }
if [ -f "$U2" ] && [ -f "$U3" ]; then
    MKEYS="AD 0 0 F 1 DA 0 0 AD 0 2 0 0 DA"
    for i in 0 2 4 6 8 10 12 14 16 18 20 22 24 26 28 30; do MKEYS="$MKEYS ${TBYTES:$i:1} ${TBYTES:$((i+1)):1} +"; done
    MKEYS="$MKEYS AD 1 7 F 5 DA 0 0 + 0 2 + 1 0 + 0 2 + 0 1 @rec $OUT/mame-dump.wav AD 1 8 0 0 GO @wait 900 @stop"
    tape KIM1_TAPE_SAVE="$OUT/ours-dump.wav" KIM1_TAPE_TRACE="$OUT/trace-closed.txt" "$OUT/kim1_tape_test" > "$OUT/tape.out" 2>&1 & p1=$!
    tape KIM1_TAPE_BOX=open KIM1_TAPE_TRACE="$OUT/trace-open.txt" "$OUT/kim1_tape_test" > "$OUT/tape-open.out" 2>&1 & p3=$!
    tape KIM1_TAPE_BOX=switch KIM1_TAPE_TRACE="$OUT/trace-switch.txt" "$OUT/kim1_tape_test" > "$OUT/tape-switch.out" 2>&1 & p4=$!
    { command -v "$MAME" > /dev/null &&
      KIM_KEYS="$MKEYS" KIM_OUT="$OUT/mame-dump.txt" timeout 600 "$MAME" kim1 -rompath "$OUT/roms" -video none -sound none \
          -nothrottle -skip_gameinfo -noplugins -autoboot_script tests/kim1_tape_referee.lua > "$OUT/mame-dump.log" 2>&1; } & p2=$!
    wait $p1; r1=$?; wait $p2; wait $p3; r3=$?; wait $p4; r4=$?
    if [ $r1 = 0 ]; then echo "PASS  tape-dump-load   ($(grep -h 'AUDIO OUT' "$OUT/tape.out"); $(grep -h '^load' "$OUT/tape.out"); $(grep -h '^ran' "$OUT/tape.out"))"
    else echo "FAIL  tape-dump-load   (see $OUT/tape.out)"; fail=$((fail + 1)); fi
    # the box closed (as built), open, and opened or closed every 997 us run the same machine: the
    # state hashed every 4 us of the whole DUMP and LOAD, and written each millisecond, is the same
    if [ $r3 = 0 ] && [ $r4 = 0 ] && [ -s "$OUT/trace-closed.txt" ] &&
       cmp -s "$OUT/trace-closed.txt" "$OUT/trace-open.txt" && cmp -s "$OUT/trace-closed.txt" "$OUT/trace-switch.txt"
    then echo "PASS  tape-box   (closed, open and switching boards: $(wc -l < "$OUT/trace-closed.txt") ms of state the same; open $(grep -h '^ran' "$OUT/tape-open.out" | sed 's/.* in //; s/ (.*//'), closed $(grep -h '^ran' "$OUT/tape.out" | sed 's/.* in //; s/ (.*//'), both tracing)"
    else echo "FAIL  tape-box   (see $OUT/trace-*.txt, $OUT/tape-open.out and $OUT/tape-switch.out)"; fail=$((fail + 1)); fi
    pids=()
    if [ -s "$OUT/mame-dump.wav" ]; then
        tape KIM1_TAPE_PLAY="$OUT/mame-dump.wav" KIM1_TAPE_LIMIT_S=25 "$OUT/kim1_tape_test" > "$OUT/tape-from-mame.out" 2>&1 & pids+=($!)
    fi
    if [ -s "$OUT/ours-dump.wav" ]; then
        KIM_KEYS="AD 0 0 F 1 DA 0 0 AD 1 7 F 9 DA 0 1 AD 1 8 7 3 @play GO @wait 900" KIM_OUT="$OUT/mame-load.txt" \
            timeout 600 "$MAME" kim1 -rompath "$OUT/roms" -cass "$OUT/ours-dump.wav" -video none -sound none -nothrottle \
            -skip_gameinfo -noplugins -autoboot_script tests/kim1_tape_referee.lua > "$OUT/mame-load.log" 2>&1 & pids+=($!)
        for c in "vr1:KIM1_TAPE_VR1=0" "c13:KIM1_TAPE_FAULT=KIM_C13:removed" "no12v:KIM1_TAPE_12V=off"; do
            tape KIM1_TAPE_PLAY="$OUT/ours-dump.wav" KIM1_TAPE_EXPECT=fail "${c#*:}" "$OUT/kim1_tape_test" > "$OUT/tape-${c%%:*}.out" 2>&1 & pids+=($!)
        done
    fi
    for p in "${pids[@]}"; do wait $p; done
    if [ -s "$OUT/mame-dump.wav" ] && grep -q PASS "$OUT/tape-from-mame.out"
    then echo "PASS  tape-from-mame   (MAME's DUMP, loaded here: $(grep -h '^load' "$OUT/tape-from-mame.out"))"
    else echo "FAIL  tape-from-mame   (see $OUT/mame-dump.log and $OUT/tape-from-mame.out)"; fail=$((fail + 1)); fi
    if [ -f "$OUT/mame-load.txt" ] && grep -q "^digits 3F 3F 3F 3F" "$OUT/mame-load.txt" &&
       grep -q "^0200 $(echo $TBYTES | sed 's/../& /g; s/ $//')\$" "$OUT/mame-load.txt"
    then echo "PASS  tape-to-mame   (this board's DUMP, loaded by MAME: 0000 shown, 16 of 16 bytes back at 0200)"
    else echo "FAIL  tape-to-mame   (see $OUT/mame-load.log and $OUT/mame-load.txt)"; fail=$((fail + 1)); fi
    # Appendix E's adjustment: the calibration tone strapped back, VR1 turned up until PLL TEST reads 1
    if tape KIM1_TAPE_PLLCAL=1 "$OUT/kim1_tape_test" > "$OUT/pllcal.out" 2>&1
    then echo "PASS  tape-pllcal   ($(grep -h '^pllcal' "$OUT/pllcal.out"))"
    else echo "FAIL  tape-pllcal   (see $OUT/pllcal.out)"; fail=$((fail + 1)); fi
    for c in "vr1:VR1 at 0 ohms" "c13:C13 open" "no12v:no +12 V on A-N"; do
        f="$OUT/tape-${c%%:*}.out"
        if [ -f "$f" ] && grep -q PASS "$f"
        then echo "PASS  tape-${c%%:*}   (${c#*:}: $(grep -h '^load' "$f"))"
        else echo "FAIL  tape-${c%%:*}   (see $f)"; fail=$((fail + 1)); fi
    done
else
    echo "FAIL  tape   (not run: no ROM files)"; fail=$((fail + 1))
fi

# the 20 mA loop: a teletype stand-in types RUBOUT at 300 baud, the monitor answers "KIM"
if [ -f "$U2" ] && KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_TTY=300 "$OUT/kim1_test" > "$OUT/tty.out" 2>&1
then echo "PASS  tty-loop   ($(grep 'printer' "$OUT/tty.out"))"
else echo "FAIL  tty-loop   (see $OUT/tty.out)"; fail=$((fail + 1)); fi
# the keyboard loop open (no current): the monitor waits on a start bit that never ends
if [ -f "$U2" ] && KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_TTY=300 KIM1_TTY_LOOP=open "$OUT/kim1_test" > "$OUT/ttyopen.out" 2>&1
then echo "PASS  tty-loop-open   ($(grep 'printer' "$OUT/ttyopen.out"))"
else echo "FAIL  tty-loop-open   (see $OUT/ttyopen.out)"; fail=$((fail + 1)); fi

# power off and on: what was typed is gone and the monitor waits for RS
if [ -f "$U2" ] && KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_COLD=1 KIM1_KEYS="AD 0 2 0 0 DA 5 5 + 6 6" "$OUT/kim1_test" > "$OUT/cold.out" 2>&1
then echo "PASS  cold-start   ($(grep 'before RS: "' "$OUT/cold.out" | sed 's/  segments.*//'); $(grep 'after RS' "$OUT/cold.out" | sed 's/  segments.*//'); $(grep 'differs' "$OUT/cold.out"))"
else echo "FAIL  cold-start   (see $OUT/cold.out)"; fail=$((fail + 1)); fi

# an empty socket's worth: the -002 with no ROM image; the monitor never runs, the display stays dark
if KIM1_U2_ROM="" KIM1_U3_ROM="$U3" KIM1_EXPECT=dark KIM1_KEYS="AD 0" "$OUT/kim1_test" > "$OUT/norom.out" 2>&1
then echo "PASS  no-u2   (U2 empty pads, display dark: $(grep 'at the end' "$OUT/norom.out"))"
else echo "FAIL  no-u2   (see $OUT/norom.out)"; fail=$((fail + 1)); fi

# nothing on the application connector: DECODE ENABLE floats high, nothing is selected
if [ -f "$U2" ] && KIM1_U2_ROM="$U2" KIM1_U3_ROM="$U3" KIM1_HOOKUP=off KIM1_EXPECT=dark KIM1_KEYS="AD 0" \
   "$OUT/kim1_test" > "$OUT/unplugged.out" 2>&1
then echo "PASS  unplugged   (display dark: $(grep 'at the end' "$OUT/unplugged.out"))"
else echo "FAIL  unplugged   (see $OUT/unplugged.out)"; fail=$((fail + 1)); fi
exit $fail
