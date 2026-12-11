#!/bin/sh
# fn5200_firmware_data.sh - makes the flash for the FujiNet 5200 cartridge's RP2354B from the owner's
# own checkout of the FujiNet firmware.
#
#   tools/fn5200_firmware_data.sh [FIRMWARE_DIR] [OUT]
#
# FIRMWARE_DIR is the firmware's pico/atari-5200/firmware folder (default: $FN5200_FW, else
# ~/dev/vendor/fujinet-org/fujinet-firmware/pico/atari-5200/firmware). OUT is the flash file
# (default: ~/.cache/fujibench/fn5200/flash.bin), outside the repository.
#
# The flash holds the layout blocks/rp2350/rp2350.h documents, not the firmware's ARM binary:
#   magic "FB2354B-FN5200" (blocks/rp2350/fn5200/fw_fn5200.h), one section:
#   CONF  the CONFIG client the firmware bakes in (baked/fujiconfigrom.h, 32K)
# Nothing it reads or writes goes into the repository. Exits non-zero when the checkout is
# missing or a check fails.
set -eu
FW=${1:-${FN5200_FW:-$HOME/dev/vendor/fujinet-org/fujinet-firmware/pico/atari-5200/firmware}}
OUT=${2:-$HOME/.cache/fujibench/fn5200/flash.bin}
HDR="$FW/baked/fujiconfigrom.h"
[ -f "$HDR" ] || { echo "fn5200_firmware_data: no $HDR (the FujiNet firmware checkout)" >&2; exit 1; }
mkdir -p "$(dirname "$OUT")"

python3 -I -c '
import re, struct, sys
hdr, out = sys.argv[1], sys.argv[2]
t = open(hdr).read()
conf = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", t[t.index("{") + 1:t.index("};")]))
if len(conf) != 32768:
    sys.exit("fujiconfigrom.h: %d bytes, not 32768" % len(conf))
if conf[0x7FE0:0x7FE4] != b"FUJI":
    sys.exit("fujiconfigrom.h: no FUJI claim at $7FE0")
off = 0x1000
head = b"FB2354B-FN5200\0\0" + struct.pack("<II", 1, 1) + b"CONF" + struct.pack("<II", off, len(conf))
body = conf + b"\xff" * (-len(conf) % 0x1000)
open(out, "wb").write(head + b"\xff" * (off - len(head)) + body)
' "$HDR" "$OUT"
COMMIT=$(git -C "$FW" rev-parse --short HEAD 2>/dev/null || echo unknown)
echo "fn5200 flash: $OUT ($(wc -c < "$OUT") bytes, CONF from fujinet-firmware $COMMIT)"
