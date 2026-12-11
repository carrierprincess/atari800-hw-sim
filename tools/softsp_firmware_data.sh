#!/bin/sh
# softsp_firmware_data.sh - programs the A2Pico's Raspberry Pi Pico flash (a W25Q16JV) with softSP
# from the owner's copies of the sources, and puts the chip in the collection as a record.
#
#   tools/softsp_firmware_data.sh [ROM] [CHIPS_DIR]
#
# ROM is the 4096-byte ROM image softSP links in as firmware[] (softSP's incbin.S takes
# ProtocolConverter/src/SoftSP-Grappler_S6.bin; default: $SOFTSP_ROM, else
# ~/dev/vendor/ProtocolConverter/src/SoftSP-Grappler_S6.bin, btb/ProtocolConverter). CHIPS_DIR is
# where the record goes (default: the collection, ~/.local/share/fujibench/chips); the record is
# <id>.chip.
#
# The flash holds the layout blocks/rp2040/rp2040.h documents, not softSP's ARM binary:
#   ROM   the ROM image (fw_softsp.h)
# Nothing it reads or writes goes into the repository. Exits non-zero when the ROM image is
# missing or is not 4096 bytes; it then writes no record, and a card given none has a blank flash.
set -eu
ROM=${1:-${SOFTSP_ROM:-$HOME/dev/vendor/ProtocolConverter/src/SoftSP-Grappler_S6.bin}}
CHIPS=${2:-$HOME/.local/share/fujibench/chips}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)

[ -f "$ROM" ] || { echo "softsp_firmware_data: no ROM image at $ROM" >&2; exit 1; }
mkdir -p "$CHIPS"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/softsp-fw.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

# The flash: header, section table, sections.
python3 -I -c '
import hashlib, struct, sys
w, rom = sys.argv[1], open(sys.argv[2], "rb").read()
if len(rom) != 4096:
    sys.exit("softsp_firmware_data: the ROM image is %d bytes, not 4096" % len(rom))
off = 0x1000
head = b"FB2040-SOFTSP\0\0\0" + struct.pack("<II", 1, 1) + b"ROM " + struct.pack("<II", off, len(rom))
open(w + "/flash.bin", "wb").write(head + b"\xff" * (off - len(head)) + rom)
print("softsp_firmware_data: ROM image md5 %s" % hashlib.md5(rom).hexdigest())
' "$WORK" "$ROM"

# Written into a chip and kept as a record.
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I"$ROOT/src" -o "$WORK/flash_chip" "$HERE/fncoleco_chip.c" \
    "$ROOT/src/blocks/w25q16/w25q16.c" "$ROOT/src/chips/chip_record.c" "$ROOT/src/graph/graph.c" -lm
FROM=$(git -C "$(dirname "$ROM")" rev-parse --short HEAD 2>/dev/null || echo unknown)
NOW=$(date -u +%Y-%m-%dT%H:%M:%SZ)
"$WORK/flash_chip" "$WORK/flash.bin" "$CHIPS" "A2Pico Pico W25Q16JV (softSP, $(basename "$ROM") from ProtocolConverter $FROM)" \
    "[{\"what\":\"programmed\",\"from\":\"$(basename "$ROM") (ProtocolConverter $FROM)\",\"by\":\"tools/softsp_firmware_data.sh\",\"at\":\"$NOW\"}]"
