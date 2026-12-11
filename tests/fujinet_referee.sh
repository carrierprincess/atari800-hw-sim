#!/bin/bash
# fujinet_referee.sh - the stock FujiNet firmware as referee for our FujiNet model.
#
# Each scenario runs twice on an 800XL, once with our FujiNet block and once with the
# stock-firmware block (FujiNet-PC over NetSIO), and the SIO traffic and the screen are compared
# (tests/fujinet_referee_compare.py). Every difference is listed; none is waved through.
#
#   FUJIBENCH_FUJINET_PC=/path/to/fujinet tests/fujinet_referee.sh [OUT_DIR] [SCENARIO...]
#
# Scenarios: config (CONFIG boots to its host list), hsio (the same with hsioindex=8), dos (CONFIG mounts dos20s.atr from the SD
# folder into D1: and boots DOS 2.0S), netio (N1: open, write, status, read, close against a TCP
# echo server on this machine, from BASIC through SIOV), tnfs (the Fuji device mounts
# tnfs.fujibench.com and lists its root, from BASIC through SIOV). The program is built from the
# committed tree (git archive HEAD) with this checkout's tests/fujinet_referee.c and both
# FujiNets' own files, so work in progress elsewhere in the tree does not enter it. Build FujiNet-PC with tools/fujinet_pc_build.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=${1:-$(mktemp -d "${TMPDIR:-/tmp}/fujinet-referee.XXXXXX")}
shift || true
SCEN=("$@")
[ ${#SCEN[@]} -eq 0 ] && SCEN=(config dos netio tnfs)
: "${FUJIBENCH_FUJINET_PC:?set FUJIBENCH_FUJINET_PC to a FujiNet-PC ATARI build (tools/fujinet_pc_build.sh)}"
DOS_ATR=${DOS_ATR:-$HOME/dev/research/references/atari810/disks/dos20s.atr}
mkdir -p "$OUT"

# build from the committed tree
SNAP="$OUT/snap"
rm -rf "$SNAP"; mkdir -p "$SNAP"
git archive HEAD src roms firmware | tar -x -C "$SNAP"
cp tests/fujinet_referee.c "$SNAP/"
cp src/blocks/fujinet_stock/*.[ch] "$SNAP/src/blocks/fujinet_stock/"
cp src/blocks/fujinet/esp32.[ch] src/blocks/fujinet/fujinet.[ch] "$SNAP/src/blocks/fujinet/"
cp src/a850.[ch] "$SNAP/src/"
(
    cd "$SNAP"
    inc="-Isrc -Isrc/chips -Iroms -Ifirmware/cart"
    src="src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/flux.c
      src/paste.c src/analog.c src/blocks/atari800/atari800.c src/blocks/atari800/atari800_board_data.c
      src/blocks/atari800/atari800xl_board_data.c src/blocks/atari800/atari130xe_board_data.c src/d810_board_data.c
      src/bench.c src/sio_cable.c src/chips/antic.c src/chips/gtia.c src/chips/pokey.c src/chips/pia6520.c
      src/cartridge.c src/drive810.c src/drive810_board.c src/chips/fd1771.c src/chips/riot6532.c src/png_out.c
      src/chips/chips_impl.c src/logic.c roms/altirraos_800.c roms/altirraos_xl.c roms/altirra_basic.c
      roms/fuji_basic.c roms/drive810_fw.c src/graph/graph.c src/bench_cart.c src/blocks/cart/cart.c
      firmware/cart/mapper.c src/vidout.c
      src/blocks/fujinet/fujinet.c src/blocks/fujinet/esp32.c src/blocks/fujinet/board_data.c src/tnfs.c
      src/fn_netio.c src/a850.c roms/fujinet_autorun.c
      src/blocks/fujinet_stock/fujinet_stock.c src/blocks/fujinet_stock/netsio_hub.c
      src/graph/state.c src/net_sim_state.c"
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o referee.o fujinet_referee.c
    nice gcc -std=gnu11 -O2 -w $inc -o "$OUT/fujinet_referee" referee.o $src -lm -lpthread
)
echo "built from $(git rev-parse --short HEAD); output in $OUT"

SD="$OUT/sd"
mkdir -p "$SD"
cp "$DOS_ATR" "$SD/dos20s.atr"
ECHO_PORT=${ECHO_PORT:-46512}

# The stock firmware starts from the device's own flash default (data/fnconfig.ini beside the
# program: the hosts SD, tnfs.fujinet.online, apps.irata.online, fujinet.atari8bit.net,
# fujinet.pl, and no high-speed index), with the [WiFi] section FujiNet-PC ships, as a FujiNet
# that has been put on a network. FujiNet-PC's own distfiles config (eight hosts, hsioindex=8)
# is not a device's. Our module's flash (the 850 relocator and handler) is the same data folder.
FNDIR=$(dirname "$FUJIBENCH_FUJINET_PC")
CONFIG="$OUT/fnconfig-device.ini"
cp "$FNDIR/data/fnconfig.ini" "$CONFIG"
tr -d '\r' < "$FNDIR/fnconfig.ini" | awk '/^\[/{w=($0 ~ /^\[WiFi\]/)} w' >> "$CONFIG"
[ "${BUILD_ONLY:-}" ] && exit 0

# BASIC: a USR stub at $0600 that calls SIOV, and a subroutine at 9000 that runs the DCB as set
SIOV_STUB='10 FOR I=0 TO 3:READ B:POKE 1536+I,B:NEXT I:DATA 104,76,89,228
20 DIM B$(256),R$(256):B$(1)=" ":B$(256)=" ":B$(2)=B$
9000 POKE 768,DV:POKE 769,1:POKE 770,CM:POKE 771,ST:A=ADR(B$):POKE 772,A-256*INT(A/256):POKE 773,INT(A/256)
9010 POKE 774,15:POKE 776,LN-256*INT(LN/256):POKE 777,INT(LN/256):POKE 778,X1:POKE 779,X2
9020 Q=USR(1536):S=PEEK(771):RETURN
'

run_pair() { # name, frames, extra args...
    local name=$1 frames=$2; shift 2
    for b in ours stock; do
        echo "== $name: $b"
        "$OUT/fujinet_referee" --block "$b" --frames "$frames" --trace "$OUT/$name.$b.trace" \
            --screen "$OUT/$name.$b.screen" --shot "$OUT/$name.$b.png" --config "$CONFIG" --flash "$FNDIR/data" "$@" | tee "$OUT/$name.$b.out"
    done
    python3 -I "$ROOT/tests/fujinet_referee_compare.py" "$OUT/$name.ours" "$OUT/$name.stock" | tee "$OUT/$name.compare" || true
}

for s in "${SCEN[@]}"; do
case $s in
config)
    run_pair config 1500 --sd "$SD" ;;
hsio)
    # CONFIG boot with hsioindex=8 in both modules' settings: the OS asks D1: for its index ($3F)
    # and reads the rest of CONFIG at high speed.
    keep=$CONFIG
    CONFIG="$OUT/fnconfig-hsio8.ini"
    sed 's/^devicename=FujiNet$/&\nhsioindex=8/' "$keep" > "$CONFIG"
    run_pair hsio 1500 --sd "$SD" --hsioindex 8
    CONFIG=$keep ;;
dos)
    # CONFIG (fujinet-config src/atari/input.c): RETURN on host 1 (SD) opens it, RETURN on the
    # first entry (dos20s.atr) picks it, 1 and RETURN choose D1:, R mounts it read-only, OPTION
    # boots it.
    run_pair dos 3600 --sd "$SD" \
        --type-at 1500 --type $'\n' --type-at 1800 --type $'\n' --type-at 2000 --type $'1\n' \
        --type-at 2150 --type 'R' --option-at 2300 ;;
netio)
    prog="$SIOV_STUB"'100 DV=113:X1=12:X2=0:LN=256:CM=79:ST=128:B$="N:TCP://127.0.0.1:'"$ECHO_PORT"'/":B$(LEN(B$)+1)=CHR$(155):GOSUB 9000:? "OPEN ";S
110 FOR W=1 TO 60:NEXT W
120 CM=83:ST=64:LN=4:X1=0:X2=0:GOSUB 9000:N=PEEK(ADR(B$))+256*PEEK(ADR(B$)+1):? "STATUS ";S;" WAITING ";N
130 IF N>0 THEN CM=82:ST=64:LN=N:X1=N:X2=0:GOSUB 9000:? "READ ";S;" ";B$(1,N)
140 B$="PING 42":CM=87:ST=128:LN=7:X1=7:X2=0:GOSUB 9000:? "WRITE ";S
150 FOR W=1 TO 60:NEXT W
160 CM=83:ST=64:LN=4:X1=0:X2=0:GOSUB 9000:N=PEEK(ADR(B$))+256*PEEK(ADR(B$)+1):? "STATUS ";S;" WAITING ";N
170 IF N>0 THEN CM=82:ST=64:LN=N:X1=N:X2=0:GOSUB 9000:? "READ ";S;" ";B$(1,N)
180 CM=67:ST=0:LN=0:X1=0:X2=0:GOSUB 9000:? "CLOSE ";S
RUN
'
    for b in ours stock; do
        echo "== netio: $b"
        "$OUT/fujinet_referee" --block "$b" --frames 20000 --trace "$OUT/netio.$b.trace" \
            --screen "$OUT/netio.$b.screen" --shot "$OUT/netio.$b.png" --config "$CONFIG" --flash "$FNDIR/data" --plug-at 300 \
            --type-at 400 --type "$prog" --after-typing 900 --echo-port "$ECHO_PORT" --echo-log "$OUT/netio.$b.echo" | tee "$OUT/netio.$b.out"
    done
    python3 -I "$ROOT/tests/fujinet_referee_compare.py" "$OUT/netio.ours" "$OUT/netio.stock" | tee "$OUT/netio.compare" || true
    diff "$OUT/netio.ours.echo" "$OUT/netio.stock.echo" > /dev/null 2>&1 || {
        echo "echo server logs (times differ by nature; the bytes should not):"
        sed 's/^[0-9.]* //' "$OUT/netio.ours.echo" > "$OUT/netio.ours.echo.bytes"
        sed 's/^[0-9.]* //' "$OUT/netio.stock.echo" > "$OUT/netio.stock.echo.bytes"
        diff "$OUT/netio.ours.echo.bytes" "$OUT/netio.stock.echo.bytes" && echo "  same bytes" || true
    } ;;
modem)
    # R1: in command mode through SIOV: a 'W' with ATDT dials the echo server, 'S' reads the
    # connection bits, a 'W' with text goes to the far end, 'S' again shows the echo waiting.
    # Concurrent mode needs the R: handler and is left to the unit test.
    prog="$SIOV_STUB"'100 DIM H$(40):DV=80:B$=CHR$(0):B$(64)=CHR$(0):B$(2)=B$:H$="ATDT127.0.0.1:'"$ECHO_PORT"'":H$(LEN(H$)+1)=CHR$(13)
110 B$(1,LEN(H$))=H$:CM=87:ST=128:LN=64:X1=LEN(H$):X2=0:GOSUB 9000:? "DIAL ";S
120 FOR W=1 TO 60:NEXT W
130 CM=83:ST=64:LN=2:X1=0:GOSUB 9000:? "STATUS ";S;" ";PEEK(ADR(B$));" ";PEEK(ADR(B$)+1)
140 B$=CHR$(0):B$(64)=CHR$(0):B$(2)=B$:B$(1,7)="PING 42":CM=87:ST=128:LN=64:X1=7:GOSUB 9000:? "WRITE ";S
150 FOR W=1 TO 60:NEXT W
160 CM=83:ST=64:LN=2:X1=0:GOSUB 9000:? "STATUS ";S;" ";PEEK(ADR(B$));" ";PEEK(ADR(B$)+1)
170 CM=65:ST=0:LN=0:X1=128:GOSUB 9000:? "DTR OFF ";S
180 CM=83:ST=64:LN=2:X1=0:GOSUB 9000:? "STATUS ";S;" ";PEEK(ADR(B$));" ";PEEK(ADR(B$)+1)
190 END
RUN
'
    for b in ours stock; do
        echo "== modem: $b"
        "$OUT/fujinet_referee" --block "$b" --frames 20000 --trace "$OUT/modem.$b.trace" \
            --screen "$OUT/modem.$b.screen" --shot "$OUT/modem.$b.png" --config "$CONFIG" --flash "$FNDIR/data" --plug-at 300 \
            --type-at 400 --type "$prog" --after-typing 900 --echo-port "$ECHO_PORT" --echo-log "$OUT/modem.$b.echo" | tee "$OUT/modem.$b.out"
    done
    python3 -I "$ROOT/tests/fujinet_referee_compare.py" "$OUT/modem.ours" "$OUT/modem.stock" | tee "$OUT/modem.compare" || true
    sed 's/^[0-9.]* //' "$OUT/modem.ours.echo" > "$OUT/modem.ours.echo.bytes" 2>/dev/null
    sed 's/^[0-9.]* //' "$OUT/modem.stock.echo" > "$OUT/modem.stock.echo.bytes" 2>/dev/null
    diff "$OUT/modem.ours.echo.bytes" "$OUT/modem.stock.echo.bytes" > /dev/null && echo "echo server: same bytes" ||
        { echo "echo server bytes differ:"; diff "$OUT/modem.ours.echo.bytes" "$OUT/modem.stock.echo.bytes" || true; } ;;
tnfs)
    # WRITE HOSTS with tnfs.fujibench.com in slot 1, MOUNT HOST 0, OPEN DIRECTORY "/",
    # READ DIRECTORY until the end, CLOSE DIRECTORY.
    prog="$SIOV_STUB"'100 B$=CHR$(0):B$(256)=CHR$(0):B$(2)=B$:DIM H$(32):H$="tnfs.fujibench.com":B$(1,LEN(H$))=H$
110 DV=112:CM=243:ST=128:LN=256:X1=0:X2=0:GOSUB 9000:? "WRITE HOSTS ";S
120 CM=244:ST=64:GOSUB 9000:? "READ HOSTS ";S;" ";B$(1,18)
130 CM=249:ST=0:LN=0:X1=0:GOSUB 9000:? "MOUNT HOST ";S
140 B$=CHR$(0):B$(256)=CHR$(0):B$(2)=B$:B$(1,1)="/":CM=247:ST=128:LN=256:X1=0:GOSUB 9000:? "OPEN DIR ";S
150 FOR E=1 TO 12:B$=CHR$(0):B$(256)=CHR$(0):B$(2)=B$:CM=246:ST=64:LN=36:X1=36:X2=0:GOSUB 9000
160 IF B$(1,1)=CHR$(127) THEN E=12:GOTO 190
170 L=1:FOR K=1 TO 36:IF B$(K,K)<>CHR$(0) THEN L=K
180 NEXT K:? E;" ";B$(1,L)
190 NEXT E:CM=245:ST=0:LN=0:X1=0:GOSUB 9000:? "CLOSE DIR ";S
200 END
RUN
'
    run_pair tnfs 20000 --plug-at 300 --type-at 400 --type "$prog" --after-typing 1200 ;;
*)
    echo "no scenario $s"; exit 2 ;;
esac
done
