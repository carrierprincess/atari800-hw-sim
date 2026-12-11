#!/usr/bin/env bash
# Boot and television checks for every machine, headless and through the window's own frame loop.
#
#   tests/smoke.sh            run everything
#   A800HW_DISK=/path/dos20s.atr A800HW_DISK_EXPECT='SELECT ITEM OR RETURN FOR MENU'
#                             the real disk the 810 boots; without it the run fails rather than skips
#   SMOKE_NO_NET=1            skip the FujiNet boots (they need the internet)
#   SMOKE_NO_WINDOW=1         skip the window checks (they need xvfb-run)
#   SMOKE_MIN_SPEED=90        lowest window speed, in percent of real time, that passes
#
# Each check runs the real program and reads what it prints. Exit status is the number of failures.
set -u
cd "$(dirname "$0")/.."
BIN=${FUJIBENCH:-./fujibench}
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-smoke.XXXXXX")
MIN_SPEED=${SMOKE_MIN_SPEED:-90}
pass=0; fail=0; n=0
pids=(); names=(); wants=(); nots=()

# start NAME WANT NOT -- command...   WANT must appear in the output, NOT (if given) must not
start() {
    local name=$1 want=$2 not=$3; shift 4
    n=$((n + 1))
    ( "$@" > "$OUT/$n.log" 2>&1 ) &
    pids+=($!); names+=("$name"); wants+=("$want"); nots+=("$not")
}

finish() {
    local i
    for i in "${!pids[@]}"; do
        wait "${pids[$i]}"
        local log="$OUT/$((n - ${#pids[@]} + i + 1)).log" ok=1
        grep -q -- "${wants[$i]}" "$log" || ok=0
        [ -n "${nots[$i]}" ] && grep -q -- "${nots[$i]}" "$log" && ok=0
        if [ $ok = 1 ]; then pass=$((pass + 1)); printf 'PASS  %s\n' "${names[$i]}"
        else fail=$((fail + 1)); printf 'FAIL  %s   (wanted "%s"; see %s)\n' "${names[$i]}" "${wants[$i]}" "$log"; fi
    done
    pids=(); names=(); wants=(); nots=()
}

LOCKED='horizontal locked.*vertical locked.*color on'

# --- headless boots: every machine, with the pin-level slice the window uses and one that used to hang
for m in "--800" "--xl" "--xe" "--xe --pal"; do
    for slice in 0 1000 2000 2114; do
        start "boot $m, pin slice $slice" "Ready" "" -- env A800HW_PIN_SLICE=$slice $BIN $m --headless 300 --text
    done
done
start "boot --xe at pin level" "Ready" "" -- $BIN --xe --no-fast --headless 300 --text
finish

# --- the television on the RF cable and on the monitor jack
for m in "--800" "--xl" "--xe"; do
    start "TV over RF, $m" "$LOCKED" "" -- $BIN $m --headless 200 --tv-shot "$OUT/tv$n.png"
    start "TV on the monitor jack, $m" "$LOCKED" "" -- $BIN $m --headless 200 --tv-monitor --tv-shot "$OUT/tvm$n.png"
done
# wrong looks wrong: with the video cable out, in the other jack, or the set off, there is no picture
start "TV with its video cable unplugged has no picture" "NOT locked.*ROLLING.*color killed" "$LOCKED" -- $BIN --xl --headless 200 --tv-cable none --tv-shot "$OUT/tvnone.png"
start "TV on the antenna input, cable in the monitor jack" "NOT locked.*ROLLING" "$LOCKED" -- $BIN --xl --headless 200 --tv-cable monitor --tv-shot "$OUT/tvwrong.png"
start "TV switched off" "NOT locked.*ROLLING" "$LOCKED" -- $BIN --xl --headless 200 --tv-off --tv-shot "$OUT/tvoff.png"
start "PAL 130XE on a PAL set" "$LOCKED" "" -- $BIN --xe --pal --tv pal --headless 200 --tv-shot "$OUT/tvp.png"
start "PAL 130XE on an NTSC set has no color" "TV (" "color on" -- $BIN --xe --pal --tv ntsc --headless 200 --tv-shot "$OUT/tvx.png"
finish

# --- booting a real disk from the 810 over the SIO cable, on every machine, with the window's slices.
# The disk is never made up: A800HW_DISK names a real image and A800HW_DISK_EXPECT text it shows.
if [ -n "${A800HW_DISK:-}" ] && [ -f "${A800HW_DISK:-}" ] && [ -n "${A800HW_DISK_EXPECT:-}" ]; then
    for m in "--800" "--xl" "--xe"; do
        for slice in 0 1000 2000; do
            if [ "$m" = "--800" ] && [ "$slice" = 0 ]; then     # the same boot with the flux model off
                start "810 boots the disk handed bytes (--no-flux), $m" "$A800HW_DISK_EXPECT" "" -- \
                    $BIN $m --no-flux --headless 1400 --nobasic --text "$A800HW_DISK"
                start "810 reads the disk as flux, $m" "810 flux: [0-9][0-9][0-9][0-9][0-9][0-9]* read pulses" "" -- \
                    $BIN $m --headless 1400 --nobasic --regs --text "$A800HW_DISK"
            fi
            if [ "$m" = "--xl" ] && [ "$slice" = 0 ]; then      # write, then read back what was written
                for fx in "" "--no-flux"; do
                    start "810 saves a program and runs it back off the disk${fx:+ ($fx)}" "ABCD" "" -- \
                        env A800HW_TYPE=$'10 ?"AB";"CD"\nSAVE "D:T"\n~~~~~~~~~~~~~~~~~~~~~~~~~NEW\nRUN "D:T"\n' A800HW_TYPE_AT=1400 \
                        $BIN $m $fx --headless 5500 --text "$A800HW_DISK"
                done
            fi
            if [ "$m" = "--800" ]; then     # no cartridge: DOS comes up in its own menu
                start "810 boots the disk, $m, pin slice $slice" "$A800HW_DISK_EXPECT" "" -- \
                    env A800HW_PIN_SLICE=$slice $BIN $m --headless 1400 --nobasic --text "$A800HW_DISK"
            else                            # BASIC is built in: DOS loads under it, and DOS<RETURN> calls it up
                start "810 boots the disk, $m, pin slice $slice" "$A800HW_DISK_EXPECT" "" -- \
                    env A800HW_PIN_SLICE=$slice A800HW_TYPE=$'DOS\n' A800HW_TYPE_AT=1400 \
                    $BIN $m --headless 2400 --text "$A800HW_DISK"
            fi
        done
    done
    finish
else
    fail=$((fail + 1))
    echo "FAIL  disk boots not run: set A800HW_DISK to a real disk image and A800HW_DISK_EXPECT to text it shows"
fi

# Apple II Plus, from the machine catalog. The disk is a real DOS 3.3 System Master, never made up.
start "Apple II Plus boots to Applesoft" "APPLE \]\[" "" -- $BIN --apple2 --headless 300 --text
start "Apple II Plus runs BASIC" "^  HI 3" "" -- \
    env A800HW_TYPE=$'10 FOR I=1 TO 3:PRINT "HI ";I:NEXT\nRUN\n' $BIN --apple2 --headless 600 --text
if [ -n "${A800HW_A2_DISK:-}" ] && [ -f "${A800HW_A2_DISK:-}" ]; then
    start "Disk II boots DOS 3.3 through the P6 PROM" "DOS VERSION 3.3" "" -- \
        $BIN --apple2 --headless 900 --text "$A800HW_A2_DISK"
    start "Disk II saves a program and runs it back off the disk" "^  ABCD" "I/O ERROR" -- \
        env A800HW_TYPE=$'NEW\n10 PRINT "AB";"CD"\nSAVE T\n~~~~~~~~~~NEW\nRUN T\n' A800HW_TYPE_AT=700 \
        $BIN --apple2 --headless 2400 --text "$A800HW_A2_DISK"
else
    echo "FAIL  Disk II tests not run: set A800HW_A2_DISK to a real DOS 3.3 System Master image"
    fail=$((fail + 1))
fi
finish

# --- FujiNet over the SIO cable (needs the internet)
if [ -z "${SMOKE_NO_NET:-}" ]; then
    for m in "--800" "--xl" "--xe"; do
        start "FujiNet CONFIG, $m" "fujinet.online" "" -- $BIN $m --headless 1500 --nobasic --no-drive --fujinet --text
    done
    finish
fi

# --- the window: same machines through the real frame loop, threads and the television panel
if [ -z "${SMOKE_NO_WINDOW:-}" ] && command -v xvfb-run > /dev/null; then
    for m in "--800" "--xl" "--xe" "--xe --pal"; do
        n=$((n + 1)); log="$OUT/$n.log"
        env -u WAYLAND_DISPLAY A800HW_STATS=1 timeout 180 xvfb-run -a -s "-screen 0 1920x1080x24" \
            $BIN $m --frames 500 --screenshot "$OUT/win$n.png" > "$log" 2>&1
        line=$(grep "^FBTEST" "$log" | tail -1)
        speed=$(sed -n 's/.* speed=\([0-9]*\).*/\1/p' <<< "$line")
        ok=1
        grep -q "Ready" "$log" || ok=0
        grep -q "h=1 v=1 color=1" <<< "$line" || ok=0
        [ "${speed:-0}" -ge "$MIN_SPEED" ] || ok=0
        if [ $ok = 1 ]; then pass=$((pass + 1)); printf 'PASS  window %s   (%s%% of real time)\n' "$m" "$speed"
        else fail=$((fail + 1)); printf 'FAIL  window %s   (%s; see %s)\n' "$m" "${line:-no report}" "$log"; fi
    done
    # several sets on one computer: each shows what its own cable and standard give it
    wintv() { # name, machine flags, displays, pattern the report must match
        n=$((n + 1)); log="$OUT/$n.log"
        env -u WAYLAND_DISPLAY A800HW_STATS=1 A800HW_DISPLAYS="$3" timeout 180 xvfb-run -a -s "-screen 0 1920x1080x24" \
            $BIN $2 --frames 500 --screenshot "$OUT/win$n.png" > "$log" 2>&1
        line=$(grep "^FBTEST" "$log" | tail -1)
        if grep -q "$4" <<< "$line"; then pass=$((pass + 1)); printf 'PASS  %s\n' "$1"
        else fail=$((fail + 1)); printf 'FAIL  %s   (%s; see %s)\n' "$1" "${line:-no report}" "$log"; fi
    }
    wintv "four sets on an NTSC 130XE: NTSC locks, PAL sets roll, unplugged set has nothing" "--xe" \
        "ntsc,pal,pal:mon,ntsc:none" "h=1 v=1 color=1 .*displays=4 tv2=pal/rf/h./v0/c0 tv3=pal/mon/h./v0/c0 tv4=ntsc/none/h0/v0/c0"
    wintv "PAL 130XE on the monitor jack: PAL set locks, NTSC set does not" "--xe --pal" \
        "ntsc:mon,pal:mon" "v=0 color=0 .*displays=2 tv2=pal/mon/h1/v1/c1"
    wintv "one set with its video cable unplugged: no lock, no color" "--xl" "ntsc:none" "h=0 v=0 color=0 .*displays=1"
    wintv "one set switched off, cabled: no lock" "--xl" "ntsc:off" "h=0 v=0 color=0 .*displays=1"
    wintv "no displays on the bench: the computer still runs" "--xl" "none" "displays=0"
fi

# Paste types on the keyboard and waits for each key to be taken; copy reads the screen back.
# The listing that comes back must be the text that went in, wrapped line and all.
pastecopy() { # name, machine flags
    local log="$OUT/paste$(tr -d ' -' <<< "$2").log"
    local prog=$'10 REM aaa BBB lower "Mixed" ^ [x] ??\r\n20 FOR I=1 TO 3:PRINT "HELLO, WORLD!!";I;I*I;" ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ":NEXT I\n30 PRINT "{^A}{^B}oo":END\n'
    A800HW_PASTE="$prog"$'LIST\n' A800HW_COPY=1 $BIN $2 --headless 2400 > "$log" 2>&1
    if [ "$(sed -n '/^LIST$/,$p' "$log" | sed -n '2,4p')" = "$(tr -d '\r' <<< "$prog" | sed -n '1,3p')" ] && grep -q "^paste: finished" "$log"
    then pass=$((pass + 1)); printf 'PASS  %s\n' "$1"
    else fail=$((fail + 1)); printf 'FAIL  %s   (see %s)\n' "$1" "$log"; fi
}
pastecopy "paste a program into the 800 and copy the listing back unchanged" "--800"
pastecopy "paste a program into the 800XL and copy the listing back unchanged" "--xl"
pastecopy "paste a program into the 130XE and copy the listing back unchanged" "--xe"

echo "Summary: $pass passed, $fail failed (logs in $OUT)"
exit $fail
