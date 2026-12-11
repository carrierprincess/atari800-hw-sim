#!/bin/bash
# The chip collection from the command line (tools/chips.c), in a folder of its own:
#   - a file burned onto a 27C128 through the programmer lands on the shelf with its hash and origin;
#   - a copy onto a blank 27C128 is a second chip with the same hash, its origin saying where from;
#   - a copy onto an AT28C256 (a bigger EEPROM) holds the image at the bottom;
#   - a chip read back to a file gives the file burned;
#   - a label can be changed; a mask ROM is made by the factory only from a dump of its size;
#   - a record whose contents were tampered with is refused;
#   - the list names every chip.
# The image is a pattern made here, not a ROM.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-chips.XXXXXX")
export FUJIBENCH_CHIPS="$OUT/shelf"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Isrc -o "$OUT/chips" tools/chips.c src/chips/chip_shelf.c \
    src/chips/chip_record.c src/chips/memchip.c src/chips/memparts.c src/blocks/memchip/memchip.c \
    src/blocks/eprom_programmer/eprom_programmer.c src/graph/graph.c src/graph/state.c -lm || { echo "FAIL  build"; exit 1; }
python3 -c "import sys; sys.stdout.buffer.write(bytes((i * 7 + (i >> 8)) & 255 for i in range(16384)))" > "$OUT/img.bin"
fail=0
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; fail=$((fail + 1)); fi; }
sha=$(sha256sum "$OUT/img.bin" | cut -c1-64)

id1=$("$OUT/chips" burn 27C128 "$OUT/img.bin" "test image")
check "burn onto a 27C128: $id1" '[ -f "$FUJIBENCH_CHIPS/$id1.chip" ]'
check "the list has it with the image's hash" 'grep -q "^$id1	27C128	test image	16384	$sha	" "$FUJIBENCH_CHIPS/index.tsv"'
check "its origin says burned from img.bin" '"$OUT/chips" show "$id1" | grep -q "\"what\":\"burned\",\"from\":\"img.bin\""'

id2=$("$OUT/chips" copy "$id1")
check "a copy is a second chip: $id2" '[ -n "$id2" ] && [ "$id2" != "$id1" ] && [ -f "$FUJIBENCH_CHIPS/$id2.chip" ]'
check "the copy has the same hash" 'grep -q "^$id2	27C128	test image	16384	$sha	" "$FUJIBENCH_CHIPS/index.tsv"'
check "its origin says copied from the first" '"$OUT/chips" show "$id2" | grep -q "\"what\":\"copied\",\"from\":\"$id1\""'

id3=$("$OUT/chips" copy "$id1" AT28C256 "on an EEPROM")
"$OUT/chips" save "$id3" "$OUT/ee.bin"
check "a copy onto an AT28C256 holds the image at the bottom" 'cmp -s -n 16384 "$OUT/img.bin" "$OUT/ee.bin"'

"$OUT/chips" save "$id2" "$OUT/back.bin"
check "the copy reads back as the file burned" 'cmp -s "$OUT/img.bin" "$OUT/back.bin"'

"$OUT/chips" label "$id2" "spare OS"
check "a new label" 'grep -q "^$id2	27C128	spare OS	" "$FUJIBENCH_CHIPS/index.tsv"'

check "the factory refuses a dump of the wrong size" '! "$OUT/chips" factory CO61598B "$OUT/ee.bin" 2>/dev/null'
idm=$("$OUT/chips" factory CO61598B "$OUT/img.bin" "mask")
check "the factory makes a CO61598B from 16K" 'grep -q "^$idm	CO61598B	mask	16384	$sha	" "$FUJIBENCH_CHIPS/index.tsv"'

cp "$FUJIBENCH_CHIPS/$id1.chip" "$FUJIBENCH_CHIPS/bad-1.chip"
python3 - "$FUJIBENCH_CHIPS/bad-1.chip" <<'EOF'
import sys
p = sys.argv[1]; b = bytearray(open(p, 'rb').read())
nl = b.index(b'\n', 8)
b[nl + 100] ^= 1
open(p, 'wb').write(bytes(b))
EOF
"$OUT/chips" list > /dev/null
check "a tampered record is refused" '! "$OUT/chips" show bad-1 2>/dev/null'
check "and is not in the list" '! grep -q "^bad-1	" "$FUJIBENCH_CHIPS/index.tsv"'
check "the list names all four chips" '[ "$(tail -n +2 "$FUJIBENCH_CHIPS/index.tsv" | wc -l)" = 4 ]'

[ $fail = 0 ] && rm -rf "$OUT"
exit $fail
