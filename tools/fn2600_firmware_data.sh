#!/bin/sh
# fn2600_firmware_data.sh - makes the data files the FujiNet 2600 cartridge block loads at run
# time (the 36-column kernel's template and tables, its font, and the twelve-column font) from
# the owner's own checkout of the FujiNet firmware. Nothing it reads or writes goes into the
# repository: the output folder is a cache outside it.
#
#   tools/fn2600_firmware_data.sh [FIRMWARE_DIR] [OUT_DIR]
#
# FIRMWARE_DIR is the firmware's pico/atari-2600/firmware folder (default: $FN2600_FW, else
# ~/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware); OUT_DIR defaults to
# ~/.cache/fujibench/fn2600. Exits non-zero when the checkout is missing or the check fails.
set -eu
FW=${1:-${FN2600_FW:-$HOME/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware}}
OUT=${2:-$HOME/.cache/fujibench/fn2600}
HERE=$(cd "$(dirname "$0")" && pwd)

for f in "$FW/src/vcs_k36.c" "$FW/include/vcs_k36.h" "$FW/include/fuji_mailbox.h" \
         "$FW/../../common/include/fuji_mailbox_proto.h" "$FW/../tools/mkfont.py"; do
    [ -f "$f" ] || { echo "fn2600_firmware_data: no $f (the FujiNet firmware checkout)" >&2; exit 1; }
done
mkdir -p "$OUT"
WORK=$(mktemp -d "$OUT/build.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

# The firmware's own font generator writes vcs_font.h, as its build does.
(cd "$WORK" && python3 "$FW/../tools/mkfont.py" > vcs_font.h)
gcc -std=gnu11 -O2 -w -I"$WORK" -I"$FW/include" -I"$FW/src" -I"$FW/../../common/include" \
    -o "$WORK/k36dump" "$HERE/fn2600_k36_dump.c"
"$WORK/k36dump" "$WORK"
for f in k36-banks.bin k36-font.bin k36-slots.txt font12.bin; do mv "$WORK/$f" "$OUT/$f"; done
echo "fn2600_firmware_data: wrote $OUT"
