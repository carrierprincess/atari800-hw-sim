#!/bin/bash
# The FujiNet-ColecoVision cartridge and its parts: the W25Q16JV serial flash on a QSPI link.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fncoleco.XXXXXX")
inc="-Isrc -Isrc/chips"
fail=0

if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/w25q16_test" tests/blocks/w25q16_test.c \
       src/blocks/w25q16/w25q16.c src/qspi_link.c src/graph/graph.c src/chips/chip_record.c > "$OUT/w25q16.log" 2>&1 &&
   "$OUT/w25q16_test" >> "$OUT/w25q16.log" 2>&1
then echo "PASS  w25q16   ($(tail -1 "$OUT/w25q16.log"))"
else echo "FAIL  w25q16   (see $OUT/w25q16.log)"; fail=$((fail + 1)); fi

rm -rf "$OUT"
exit $fail
