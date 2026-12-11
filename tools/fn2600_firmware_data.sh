#!/bin/sh
# fn2600_firmware_data.sh - programs an RP2354A for the FujiNet 2600 cartridge from the owner's own
# checkout of the FujiNet firmware, and puts the chip in the collection as a record.
#
#   tools/fn2600_firmware_data.sh [FIRMWARE_DIR] [CHIPS_DIR]
#
# FIRMWARE_DIR is the firmware's pico/atari-2600/firmware folder (default: $FN2600_FW, else
# ~/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware). CHIPS_DIR is where the record
# goes (default: the collection, ~/.local/share/fujibench/chips); the record is <id>.chip.
#
# The flash holds the layout blocks/rp2350/rp2350.h documents, not the firmware's ARM binary:
#   CONF  the CONFIG client the firmware bakes in (baked/fujiconfigrom.h)
#   KBNK, KSLT, KFNT  the 36-column kernel's template, tables and font, which tools/fn2600_k36_dump.c
#         learns from the firmware's own generator (src/vcs_k36.c) and checks byte for byte
#   FN12  the twelve-column font from the firmware's tools/mkfont.py
#   ARBI  the Supercharger BIOS the firmware bakes in (baked/vcsarbios.h, its arbios.asm assembled)
# Nothing it reads or writes goes into the repository. Exits non-zero when the checkout is
# missing or a check fails.
set -eu
FW=${1:-${FN2600_FW:-$HOME/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware}}
CHIPS=${2:-$HOME/.local/share/fujibench/chips}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)

for f in "$FW/src/vcs_k36.c" "$FW/include/vcs_k36.h" "$FW/include/fuji_mailbox.h" "$FW/baked/fujiconfigrom.h" "$FW/baked/vcsarbios.h" \
         "$FW/../../common/include/fuji_mailbox_proto.h" "$FW/../tools/mkfont.py"; do
    [ -f "$f" ] || { echo "fn2600_firmware_data: no $f (the FujiNet firmware checkout)" >&2; exit 1; }
done
mkdir -p "$CHIPS"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/fn2600-fw.XXXXXX")
trap 'rm -rf "$WORK"' EXIT

# The kernel and the fonts, from the firmware's own generators.
(cd "$WORK" && python3 "$FW/../tools/mkfont.py" > vcs_font.h)
gcc -std=gnu11 -O2 -w -I"$WORK" -I"$FW/include" -I"$FW/src" -I"$FW/../../common/include" \
    -o "$WORK/k36dump" "$HERE/fn2600_k36_dump.c"
"$WORK/k36dump" "$WORK"

# The flash: header, section table, sections.
python3 -I -c '
import re, struct, sys
w, hdr = sys.argv[1], sys.argv[2]
def baked(path):
    t = open(path).read()
    return bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", t[t.index("{") + 1:t.index("};")]))
conf, arbi = baked(hdr), baked(sys.argv[3])
if len(arbi) != 2048:
    sys.exit("vcsarbios.h: %d bytes, not 2048" % len(arbi))
secs = [(b"CONF", conf)] + [(tag, open(w + "/" + name, "rb").read()) for tag, name in
        ((b"KBNK", "k36-banks.bin"), (b"KSLT", "k36-slots.txt"), (b"KFNT", "k36-font.bin"), (b"FN12", "font12.bin"))] + [(b"ARBI", arbi)]
off = 0x1000
table, body = b"", b""
for tag, data in secs:
    table += tag + struct.pack("<II", off + len(body), len(data))
    body += data
    body += b"\xff" * (-len(body) % 0x1000)
head = b"FB2354A-FN2600\0\0" + struct.pack("<II", 1, len(secs)) + table
open(w + "/flash.bin", "wb").write(head + b"\xff" * (off - len(head)) + body)
' "$WORK" "$FW/baked/fujiconfigrom.h" "$FW/baked/vcsarbios.h"

# Flashed into a chip and kept as a record.
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I"$ROOT/src" -o "$WORK/fn2600_chip" "$HERE/fn2600_chip.c" \
    "$ROOT/src/blocks/rp2350/rp2350.c" "$ROOT/src/blocks/rp2350/fujisid/fw_fujisid.c" "$ROOT/firmware/fujisid/slightsid.c" "$ROOT/firmware/fujisid/litesid.c" "$ROOT/src/chips/mos6581_waves.c" "$ROOT/src/blocks/rp2350/fn2600/fw_fn2600.c" "$ROOT/src/blocks/rp2350/fn2600/display.c" "$ROOT/src/blocks/rp2350/fn2600/vcs_render.c" \
    "$ROOT/src/blocks/rp2350/coleco/fw_fujicoleco.c" "$ROOT/src/blocks/rp2350/coleco/colmap.c" "$ROOT/src/blocks/rp2350/common/fujibus.c" "$ROOT/src/blocks/rp2350/common/fuji_cfg.c" "$ROOT/src/blocks/rp2350/kim1card/fw_kim1card.c" \
    "$ROOT/src/blocks/rp2350/fn5200/fw_fn5200.c" "$ROOT/src/blocks/rp2350/fn5200/a52map.c" "$ROOT/src/blocks/rp2350/fn5200/a52map_db.c" "$ROOT/src/blocks/rp2350/fn5200/fuji_load.c" "$ROOT/src/blocks/rp2350/fn5200/fuji_crc.c" \
    "$ROOT/src/chips/chip_record.c" "$ROOT/src/graph/graph.c" "$ROOT/src/graph/state.c" -lm
COMMIT=$(git -C "$FW" rev-parse --short HEAD 2>/dev/null || echo unknown)
NOW=$(date -u +%Y-%m-%dT%H:%M:%SZ)
"$WORK/fn2600_chip" "$WORK/flash.bin" "$CHIPS" "FujiNet 2600 RP2354A (fujinet-firmware $COMMIT)" \
    "[{\"what\":\"flashed\",\"from\":\"fujinet-firmware $COMMIT\",\"by\":\"tools/fn2600_firmware_data.sh\",\"at\":\"$NOW\"}]"
