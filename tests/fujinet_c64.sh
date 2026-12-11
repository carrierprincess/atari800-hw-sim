#!/bin/bash
# A Commodore 64 loads from the FujiNet on its serial bus (tests/blocks/fujinet_c64_test.c): the
# C64, its keyboard, the FujiNet board (hardware/fujinet-c64) with its ESP32-WROVER-E module block
# running the stock FujiNet IEC firmware, and a USB power adapter are blocks joined by links.
# The board's flash folder is made from the FujiNet firmware's own IEC flash files
# (data/webui/device_specific/BUILD_IEC) and its settings file rendered from the firmware's
# template (data/webui/template/fnconfig.tmpl.ini, whose blocks keep their stock content), which
# are not in this repository: FUJINET_FW names the
# firmware checkout (default /home/user/dev/vendor/fujinet-org/fujinet-firmware). The C64 ROMs come
# from C64_ROMS (default VICE's /usr/share/vice/C64). A test without them says "not run" and fails.
# TNFSD, if set, is a tnfsd binary (spectrumero's TNFS server): the TNFS test runs one on this
# computer's TNFS port (16384), serving a copy of the same firmware files, and loads from it by
# Meatloaf's tnfs:// URL. Without it the TNFS test says "not run" and fails.
# C64_D64, if set, is a real C64 disk image: the CONFIG test puts a copy on the board's SD card,
# browses the card, mounts the image in drive slot 1, leaves CONFIG with RUN/STOP-RESTORE and lists
# the drive with LOAD"$",8; each line must match the image's directory as VICE's c1541 reads it.
# Without it (or without c1541) that part says "not run" and fails.
cd "$(dirname "$0")/.."
FW=${FUJINET_FW:-/home/user/dev/vendor/fujinet-org/fujinet-firmware}
if [ ! -f "$FW/data/webui/device_specific/BUILD_IEC/fb64" ]; then
    echo "FAIL  fujinet-c64 not run: set FUJINET_FW to a FujiNet firmware checkout"
    exit 1
fi
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fnc64.XXXXXX")
mkdir -p "$OUT/flash"
cp "$FW"/data/webui/device_specific/BUILD_IEC/* "$OUT/flash/"
grep -v '^{%' "$FW/data/webui/template/fnconfig.tmpl.ini" > "$OUT/flash/fnconfig.ini"
inc="-Isrc -Isrc/chips"
MINE="src/blocks/fujinet_c64/fujinet_c64.c src/blocks/esp32/fw_fujinet_iec.c src/blocks/esp32/fniec_dev.c
  src/blocks/esp32/fniec_vfs.c src/blocks/esp32/fniec_fuji.c src/blocks/esp32/fniec_net.c"
SRC="src/blocks/c64/c64.c src/blocks/c64/board_data.c src/blocks/mos6510/mos6510.c
  src/blocks/mos251715/mos251715.c src/blocks/mos656x/mos656x.c src/blocks/mos8701/mos8701.c
  src/blocks/rom/rom.c src/blocks/dram41464/dram41464.c src/blocks/sram2114/sram2114.c src/blocks/ttl/ttl.c
  src/blocks/mos6526/mos6526.c src/blocks/c64_keyboard/c64_keyboard.c src/blocks/fujinet_c64/board_data.c
  $(ls src/blocks/esp32/*.c | grep -v -e /fw_fujinet_iec.c -e /fniec_)
  src/blocks/usb_power/usb_power.c src/tnfs.c src/fn_netio.c src/tv.c src/blocks/monitor/monitor.c src/png_out.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c src/chips/chip_record.c"
ok=1
for f in tests/blocks/fujinet_c64_test.c $MINE; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$(basename "$f" .c).o" "$f" 2>> "$OUT/build.log" || ok=0
done
[ $ok = 1 ] && gcc -std=gnu11 -O2 -w $inc -o "$OUT/test" "$OUT"/*.o $SRC -lm -lpthread 2>> "$OUT/build.log" || ok=0
fail=0
run() { # name, extra argument
    if [ $ok = 1 ] && "$OUT/test" "$OUT/flash" $2 > "$OUT/$1.out" 2>&1
    then echo "PASS  $1   ($(tail -1 "$OUT/$1.out"))"
    else echo "FAIL  $1   (see $OUT/build.log and $OUT/$1.out)"; grep -E "FAIL|not run" "$OUT/$1.out" 2>/dev/null | head -8
         tail -5 "$OUT/build.log"; fail=$((fail + 1)); fi
}
run fujinet-c64
# CONFIG loads 22 KB at the stock KERNAL's speed: about a minute of the C64's time
if [ -n "${C64_D64:-}" ] && [ -f "$C64_D64" ] && command -v c1541 > /dev/null; then
    mkdir -p "$OUT/sd"
    cp "$C64_D64" "$OUT/sd/"
    c1541 -attach "$C64_D64" -dir > "$OUT/d64-dir.txt" 2> /dev/null
    name=$(basename "$C64_D64" | tr 'a-z' 'A-Z' | cut -c1-8)
    run fujinet-c64-config "config $OUT/sd $name $OUT/d64-dir.txt"
else
    run fujinet-c64-config config
    echo "FAIL  fujinet-c64-mount not run: set C64_D64 to a real C64 disk image (and install VICE's c1541)"; fail=$((fail + 1))
fi
if [ -n "${TNFSD:-}" ] && [ -x "$TNFSD" ]; then
    if ss -uln 2>/dev/null | grep -q ':16384 '; then
        echo "FAIL  fujinet-c64-tnfs not run: something already holds UDP port 16384"; fail=$((fail + 1))
    else
        mkdir -p "$OUT/tnfsroot"
        cp "$FW"/data/webui/device_specific/BUILD_IEC/* "$OUT/tnfsroot/"
        "$TNFSD" "$OUT/tnfsroot" > "$OUT/tnfsd.log" 2>&1 &
        tnfsd_pid=$!
        sleep 1
        run fujinet-c64-tnfs "tnfs 127.0.0.1"
        kill "$tnfsd_pid"
    fi
else
    echo "FAIL  fujinet-c64-tnfs not run: set TNFSD to a tnfsd binary"; fail=$((fail + 1))
fi
exit $fail
