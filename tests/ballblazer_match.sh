#!/usr/bin/env bash
# ballblazer_match.sh - two Atari 5200s with FujiNet 5200 cartridges play the FujiNet Ballblazer
# through the project's relay (server/c), run on this machine (tests/blocks/ballblazer_match_test.c).
#
# Nothing of the game, the BIOS or the firmware is in the repository; they load from files:
#   A5200_BIOS     the 2K 5200 BIOS (FujiNet uses Altirra's 5200 OS)
#   FN5200_FLASH   the cartridge RP's flash image (rp2350.h layout, FujiNet's baked CONFIG); when
#                  unset, tools/fn5200_firmware_data.sh makes it into BB_OUT from FN5200_FW
#   BB_IMAGE       Ballblazer.a52, the netplay image (TNFS apps.irata.online/ATARI-5200/FUJINET)
#   BB_PROJECT     the fujinet-atari5200-ballblazer checkout (default ~/dev/vendor/fujinet-org/...):
#                  its relay (server/c, built into BB_OUT) and its src/gen/simcells.inc
#   BB_OUT         pictures and logs (default /tmp/ballblazer-match)
#   BB_RUNS        the runs (default "match latency"); empty builds the relay and the test only
# Runs: "match" (a one-minute match to GAME OVER, then the guest is unplugged and plugged back:
# OPPONENT LEFT), "latency" (every byte held 75 ms each way, +150 ms round trip: in lockstep, then
# the guest is unplugged for good: CONNECTION LOST). Each run is paced to the wall clock.
set -u
cd "$(dirname "$0")/.."
: "${A5200_BIOS:?}" "${BB_IMAGE:?}"
PROJ=${BB_PROJECT:-$HOME/dev/vendor/fujinet-org/fujinet-atari5200-ballblazer}
OUT=${BB_OUT:-/tmp/ballblazer-match}
RUNS=${BB_RUNS-match latency}
mkdir -p "$OUT"
if [ -z "${FN5200_FLASH:-}" ]; then
    FN5200_FLASH="$OUT/fn5200-flash.bin"
    tools/fn5200_firmware_data.sh "${FN5200_FW:-}" "$FN5200_FLASH" > "$OUT/flash.log" 2>&1 ||
        { echo "FAIL  fn5200 flash (see $OUT/flash.log)"; exit 1; }
fi
export FN5200_FLASH
fail=0

RELAY="$OUT/bb-relay"
cc -std=c11 -O2 -D_GNU_SOURCE -o "$RELAY" "$PROJ/server/c/src/bb-relay.c" "$PROJ/server/c/src/lobby.c" -lpthread \
    > "$OUT/relay-build.log" 2>&1 || { echo "FAIL  relay build (see $OUT/relay-build.log)"; exit 1; }

RP="src/blocks/rp2350/rp2350.c src/blocks/rp2350/fujisid/fw_fujisid.c firmware/fujisid/slightsid.c firmware/fujisid/litesid.c src/chips/mos6581_waves.c src/blocks/rp2350/coleco/fw_fujicoleco.c src/blocks/rp2350/coleco/colmap.c
  src/blocks/rp2350/common/fujibus.c src/blocks/rp2350/common/fuji_cfg.c src/blocks/rp2350/fn2600/fw_fn2600.c
  src/blocks/rp2350/kim1card/fw_kim1card.c src/blocks/rp2350/fn2600/display.c src/blocks/rp2350/fn2600/vcs_render.c
  src/blocks/rp2350/fn5200/fw_fn5200.c src/blocks/rp2350/fn5200/a52map.c src/blocks/rp2350/fn5200/a52map_db.c
  src/blocks/rp2350/fn5200/fuji_load.c src/blocks/rp2350/fn5200/fuji_crc.c"
A52="src/blocks/atari5200/atari5200.c src/blocks/sally/sally.c src/blocks/antic/antic.c src/blocks/gtia/gtia.c
  src/blocks/pokey/pokey.c src/chips/antic.c src/chips/gtia.c src/chips/pokey.c src/chips/chips_impl.c
  src/blocks/memchip/memchip.c src/chips/memchip.c src/chips/chip_record.c src/chips/memparts.c src/graph/state.c
  src/blocks/cx52/cx52.c src/a5200_cable.c src/blocks/monitor/monitor.c src/tv.c"
if ! { gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc -c -o "$OUT/match.o" tests/blocks/ballblazer_match_test.c &&
       gcc -std=gnu11 -O2 -w -Isrc -o "$OUT/match_test" "$OUT/match.o" \
       src/blocks/fujinet5200/fujinet5200.c $RP $A52 src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_2600.c src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c \
       src/blocks/esp32s3/fw_fujinet_kim1.c src/usb_cdc_link.c src/tnfs.c src/fn_netio.c src/graph/graph.c src/png_out.c \
       src/emmc_link.c src/qspi_link.c src/blocks/w25q16/w25q16.c -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  ballblazer build (see $OUT/build.log)"; exit 1
fi

for run in $RUNS; do
    port=$((19800 + RANDOM % 100))
    for d in host guest; do
        rm -rf "$OUT/$run/sd-$d"; mkdir -p "$OUT/$run/sd-$d"
        ln -s "$(realpath "$BB_IMAGE")" "$OUT/$run/sd-$d/Ballblazer.a52"
    done
    "$RELAY" --port "$port" --delay 15 --fixed-seed 4242 --debug > "$OUT/$run/relay.log" 2>&1 &
    rpid=$!
    for _ in $(seq 40); do ss -ltn | grep -q ":$port " && break; sleep 0.25; done
    case $run in
        match)   env_run="BB_LEAVE=replug" ;;
        latency) env_run="BB_LEAVE=unplug BB_LEAVE_TICK=2400 BB_PROXY_MS=75" ;;
        *)       env_run="" ;;
    esac
    env $env_run BB_PORT=$port BB_OUT="$OUT/$run" BB_SD_HOST="$OUT/$run/sd-host" BB_SD_GUEST="$OUT/$run/sd-guest" \
        BB_SIMCELLS="$PROJ/src/gen/simcells.inc" "$OUT/match_test" > "$OUT/$run/console.log" 2>&1
    rc=$?
    kill "$rpid" 2> /dev/null; wait "$rpid" 2> /dev/null
    m=$(grep -c "match: host" "$OUT/$run/relay.log"); mm=$(grep -c "CRC MISMATCH" "$OUT/$run/relay.log")
    ok=$(grep -o "crc ok through tick [0-9]*" "$OUT/$run/relay.log" | tail -1)
    detail="$(grep '^RESULT' "$OUT/$run/console.log" | sed 's/^RESULT //' | paste -sd ';' -); relay: $m match, $mm CRC mismatches, ${ok:-no crc ok}"
    if [ $rc = 0 ] && [ "$m" -ge 1 ] && [ "$mm" = 0 ] && [ -n "$ok" ]
    then echo "PASS  ballblazer-$run   ($detail)"
    else echo "FAIL  ballblazer-$run   ($detail; see $OUT/$run/console.log)"; fail=$((fail + 1)); fi
done
exit $fail
