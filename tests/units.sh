#!/bin/bash
# Small self-contained tests of pieces that do not need a whole machine.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-units.XXXXXX)
fail=0
run() { # name, sources...
    local name=$1; shift
    if gcc -std=c11 -Wall -Wextra -Werror -Isrc -Ifirmware/cart -o "$OUT/$name" "$@" 2> "$OUT/$name.log" && "$OUT/$name" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; fail=$((fail + 1)); fi
}
run pio tests/pio/pio_test.c src/pio.c
run cart-mapper firmware/cart/mapper_test.c firmware/cart/mapper.c
run graph tests/core/graph_test.c src/core/graph.c
run cart tests/core/cart_test.c src/blocks/cart/cart.c src/core/graph.c firmware/cart/mapper.c
# every board carries the site's name on its front silkscreen (tools/stamp_fujibench.py puts it there)
for b in hardware/*/*.kicad_pcb; do
    if grep -A2 '(gr_text "fujibench.com"' "$b" | grep -q '(layer "F.SilkS")'
    then echo "PASS  silkscreen name   ($b)"
    else echo "FAIL  silkscreen name   ($b has no fujibench.com on F.SilkS: run tools/stamp_fujibench.py on it)"; fail=$((fail + 1)); fi
done
exit $fail
