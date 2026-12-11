#!/bin/sh
# fncoleco_firmware_data.sh - programs a W25Q16JV for the FujiNet-ColecoVision cartridge (its U5,
# the RP2350A's flash) from the owner's own checkout of the FujiNet firmware, and puts the chip in
# the collection as a record.
#
#   tools/fncoleco_firmware_data.sh [FIRMWARE_DIR] [CHIPS_DIR]
#
# FIRMWARE_DIR is the firmware's pico/coleco/firmware folder (default: $FNCOLECO_FW, else
# ~/dev/vendor/fujinet-org/fujinet-firmware/pico/coleco/firmware). CHIPS_DIR is where the record
# goes (default: the collection, ~/.local/share/fujibench/chips); the record is <id>.chip.
#
# The flash holds the layout blocks/rp2350/rp2350.h documents, not the firmware's ARM binary:
#   CONF  the CONFIG client the firmware bakes in (baked/fujiconfigrom.h, fujinet-config's coleco
#         build)
# Nothing it reads or writes goes into the repository. Exits non-zero when the checkout is
# missing or a check fails.
set -eu
FW=${1:-${FNCOLECO_FW:-$HOME/dev/vendor/fujinet-org/fujinet-firmware/pico/coleco/firmware}}
CHIPS=${2:-$HOME/.local/share/fujibench/chips}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)

[ -f "$FW/baked/fujiconfigrom.h" ] || { echo "fncoleco_firmware_data: no $FW/baked/fujiconfigrom.h (the FujiNet firmware checkout)" >&2; exit 1; }
mkdir -p "$CHIPS"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/fncoleco-fw.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

# The flash: header, section table, sections.
python3 -I -c '
import re, struct, sys
w, hdr = sys.argv[1], sys.argv[2]
t = open(hdr).read()
size = int(re.search(r"#define FUJI_CONFIGROM_SIZE (\d+)", t).group(1))
conf = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", t[t.index("{") + 1:t.index("};")]))
if len(conf) != size:
    sys.exit("fncoleco_firmware_data: the CONFIG image is %d bytes, its header says %d" % (len(conf), size))
secs = [(b"CONF", conf)]
off = 0x1000
table, body = b"", b""
for tag, data in secs:
    table += tag + struct.pack("<II", off + len(body), len(data))
    body += data
    body += b"\xff" * (-len(body) % 0x1000)
head = b"FB2350-FNCOLECO\0" + struct.pack("<II", 1, len(secs)) + table
open(w + "/flash.bin", "wb").write(head + b"\xff" * (off - len(head)) + body)
' "$WORK" "$FW/baked/fujiconfigrom.h"

# Written into a chip and kept as a record.
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I"$ROOT/src" -o "$WORK/fncoleco_chip" "$HERE/fncoleco_chip.c" \
    "$ROOT/src/blocks/w25q16/w25q16.c" "$ROOT/src/chips/chip_record.c" "$ROOT/src/graph/graph.c" -lm
COMMIT=$(git -C "$FW" rev-parse --short HEAD 2>/dev/null || echo unknown)
NOW=$(date -u +%Y-%m-%dT%H:%M:%SZ)
"$WORK/fncoleco_chip" "$WORK/flash.bin" "$CHIPS" "FujiNet-ColecoVision W25Q16JV (fujinet-firmware $COMMIT)" \
    "[{\"what\":\"programmed\",\"from\":\"fujinet-firmware $COMMIT\",\"by\":\"tools/fncoleco_firmware_data.sh\",\"at\":\"$NOW\"}]"
