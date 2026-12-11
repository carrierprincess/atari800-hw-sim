#!/bin/bash
# The Commodore 64's tests: its chips as blocks and its board, checked against VICE.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-c64.XXXXXX)
fail=0
C64_SRC="src/blocks/c64/c64.c src/blocks/c64/board_data.c src/blocks/mos6510/mos6510.c
  src/blocks/mos251715/mos251715.c src/blocks/mos656x/mos656x.c src/blocks/mos8701/mos8701.c
  src/blocks/rom/rom.c src/blocks/dram41464/dram41464.c src/blocks/sram2114/sram2114.c src/blocks/ttl/ttl.c src/blocks/mos6526/mos6526.c
  src/net_sim.c src/ic_models.c src/ic_models_xl.c src/ic_models_a2.c src/chips_impl.c src/core/graph.c"
run() { # name, test source, sources
    local name=$1 inc="-Isrc -Ichips -Iroms -Ithird_party"
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$name.o" "$2" 2> "$OUT/$name.log" &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/$name" "$OUT/$name.o" $3 -lm -lpthread 2>> "$OUT/$name.log" &&
       "$OUT/$name" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; fail=$((fail + 1)); fi
}
run c64-pla tests/core/c64_pla_test.c "src/blocks/mos251715/mos251715.c src/core/graph.c"
run c64-boot tests/core/c64_boot_test.c "$C64_SRC"
exit $fail
