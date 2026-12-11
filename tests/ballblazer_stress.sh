#!/usr/bin/env bash
# ballblazer_stress.sh - N pairs of Atari 5200s with FujiNet 5200 carts play Ballblazer at the same
# time through one relay (server/c of fujinet-atari5200-ballblazer) on this machine.
#
#   tests/ballblazer_stress.sh [PAIRS]          (default 2)
#
# Each pair is one process of tests/blocks/ballblazer_match_test.c (two consoles, paced to the wall
# clock) playing a one-minute match to GAME OVER. The pairs start one after another: pair k boots
# once the relay has matched pair k-1, so each guest finds only its own host waiting in the lobby
# and challenges it. Player names come from the bot-names list in order (BB_NAMES, default
# ~/dev/projects/fuji-plans/bot-names.md): pair 1 is Roxxi vs Candi, pair 2 Destinee vs Starla, ...
# Each console's FujiNet has its own address, as in its own home: pair k's host is 127.0.0.<2k>
# and its guest 127.0.0.<2k+1> (the relay allows 8 connections from one address). The consoles'
# sets are left out (BB_TV=off): the players read the consoles' RAM, not the picture.
#
# Same inputs as tests/ballblazer_match.sh (A5200_BIOS, BB_IMAGE, FN5200_FLASH or FN5200_FW,
# BB_PROJECT), and:
#   BB_OUT         logs and pictures, one folder per pair (default /tmp/ballblazer-stress)
#   BB_DELAY       the relay's input delay in ticks (default 15, as fujinet.online)
#   BB_PROXY_MS    a delay each way for every pair (default none)
#   BB_SECS        the most any pair runs (default: the match test's own, 900 s)
#   BB_TV          "on" puts a set on every console's RF lead, as tests/ballblazer_match.sh does
#   BB_MATCH_WAIT  seconds to wait for a pair to be matched before starting the next (default 120)
# A pair passes when its consoles' sim hashes agree at every tick compared, both reach GAME OVER at
# the same tick with the same score, and their diagnostic counters are zero. The run passes when
# every pair passes and the relay logged N matches and no CRC mismatch. Prints one line per pair,
# the relay's slowest link and a summary; exits with the number of failures.
set -u
cd "$(dirname "$0")/.."
N=${1:-2}
OUT=${BB_OUT:-/tmp/ballblazer-stress}
PROJ=${BB_PROJECT:-$HOME/dev/vendor/fujinet-org/fujinet-atari5200-ballblazer}
NAMES_FILE=${BB_NAMES:-$HOME/dev/projects/fuji-plans/bot-names.md}
mkdir -p "$OUT"

BB_OUT="$OUT" BB_RUNS= bash tests/ballblazer_match.sh || exit 1
[ -n "${FN5200_FLASH:-}" ] || FN5200_FLASH="$OUT/fn5200-flash.bin"

# the names, in order, wrapping with a number when the list runs out (at most 8 characters)
mapfile -t base < <(sed -n '/^[A-Z][A-Za-z]*,/p' "$NAMES_FILE" 2>/dev/null | tr ',' '\n' | tr -d ' ' | grep .)
[ ${#base[@]} -ge 2 ] || base=(Roxxi Candi Destinee Starla Jazmyn Krystal Bambi Diamond)
name() { local i=$1 n=${#base[@]}; local s=${base[$((i % n))]}; [ $((i / n)) -gt 0 ] && s="${s:0:7}$((i / n + 1))"; echo "${s:0:8}"; }

port=$((19700 + RANDOM % 100))
"$OUT/bb-relay" --port "$port" --delay "${BB_DELAY:-15}" --fixed-seed 4242 > "$OUT/relay.log" 2>&1 &
rpid=$!
for _ in $(seq 40); do ss -ltn | grep -q ":$port " && break; sleep 0.25; done

pids=()
t0=$(date +%s)
for k in $(seq 1 "$N"); do
    d="$OUT/pair$k"
    rm -rf "$d"; mkdir -p "$d/sd-host" "$d/sd-guest"
    ln -s "$(realpath "$BB_IMAGE")" "$d/sd-host/Ballblazer.a52"
    ln -s "$(realpath "$BB_IMAGE")" "$d/sd-guest/Ballblazer.a52"
    h=$(name $((2 * k - 2))); g=$(name $((2 * k - 1)))
    echo "$h vs $g" > "$d/names"
    env BB_LEAVE=none ${BB_SECS:+BB_SECS=$BB_SECS} BB_TV="${BB_TV:-off}" BB_PORT=$port BB_OUT="$d" BB_SD_HOST="$d/sd-host" BB_SD_GUEST="$d/sd-guest" \
        BB_HOST_NAME="$h" BB_GUEST_NAME="$g" BB_HOST_ADDR="127.0.0.$((2 * k))" BB_GUEST_ADDR="127.0.0.$((2 * k + 1))" FN5200_FLASH="$FN5200_FLASH" BB_SIMCELLS="$PROJ/src/gen/simcells.inc" \
        ${BB_PROXY_MS:+BB_PROXY_MS=$BB_PROXY_MS} "$OUT/match_test" > "$d/console.log" 2>&1 &
    pids+=($!)
    # the next pair boots once this one is matched
    if [ "$k" -lt "$N" ]; then
        for _ in $(seq "${BB_MATCH_WAIT:-120}"); do
            [ "$(grep -c 'match: host' "$OUT/relay.log")" -ge "$k" ] && break
            kill -0 "${pids[-1]}" 2> /dev/null || break
            sleep 1
        done
    fi
done
fail=0
for k in $(seq 1 "$N"); do
    wait "${pids[$((k - 1))]}"; rc=$?
    d="$OUT/pair$k"
    detail="$(cat "$d/names"); $(grep -E '^(RESULT|OVER)' "$d/console.log" | sed 's/^RESULT //' | paste -sd ';' -)"
    if [ $rc = 0 ]; then echo "PASS  ballblazer-pair$k   ($detail)"
    else echo "FAIL  ballblazer-pair$k   ($detail; see $d/console.log)"; fail=$((fail + 1)); fi
done
kill "$rpid" 2> /dev/null; wait "$rpid" 2> /dev/null
m=$(grep -c "match: host" "$OUT/relay.log"); mm=$(grep -c "CRC MISMATCH" "$OUT/relay.log")
slow=$(grep -o "link <[^>]*>: tick [0-9]*, [0-9.]* ticks/s, [0-9]* of [0-9]* frames dropped" "$OUT/relay.log" |
       sort -t, -k2 -g | head -1)
echo "relay: $m of $N matched, $mm CRC mismatches; slowest link: ${slow:-none}"
[ "$m" = "$N" ] || fail=$((fail + 1))
[ "$mm" = 0 ] || fail=$((fail + 1))
echo "$([ $fail = 0 ] && echo PASS || echo FAIL)  ballblazer-stress   ($N pairs, $(( $(date +%s) - t0 )) s)"
exit $fail
