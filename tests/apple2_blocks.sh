#!/bin/bash
# The Apple II Plus as blocks: the main board, the Disk II card in slot 6 and a Disk II drive
# (tests/blocks/apple2_disk2_test.c), and the board's video output into a set
# (tests/blocks/apple2_video_test.c). The disk test needs a real DOS 3.3 System Master image,
# which is not in the repository: set A800HW_A2_DISK to its path.
# The ROM images are never in the repository either: A800HW_A2_ROM, A800HW_A2_CHARGEN,
# A800HW_A2_P5 and A800HW_A2_P6 name them, and each unset one is taken from
# /home/user/dev/research/references/apple2/roms/. A test without them says "not run" and fails.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-a2.XXXXXX)
inc="-Isrc -Isrc/chips -Itests/blocks"
A2_SRC="src/blocks/apple2/apple2.c src/blocks/disk2_card/disk2_card.c src/blocks/disk2_drive/disk2_drive.c
  src/flux.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/tv.c src/blocks/monitor/monitor.c"
fail=0
run() { # name, test source, arguments...
    local name=$1 src=$2; shift 2
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/$name.o" "$src" 2> "$OUT/$name.log" &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/blocks.o" src/blocks/apple2/apple2.c 2>> "$OUT/$name.log" &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/$name" "$OUT/$name.o" $A2_SRC -lm -lpthread 2>> "$OUT/$name.log" &&
       "$OUT/$name" "$@" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name   ($(tail -1 "$OUT/$name.out"))"
    else echo "FAIL  $name   (see $OUT/$name.log and $OUT/$name.out)"; grep -E "FAIL|not run" "$OUT/$name.out" | head -8; fail=$((fail + 1)); fi
}
if [ -n "${A800HW_A2_DISK:-}" ] && [ -f "${A800HW_A2_DISK:-}" ]; then
    run apple2-disk2 tests/blocks/apple2_disk2_test.c "$A800HW_A2_DISK"
else
    echo "FAIL  apple2-disk2 not run: set A800HW_A2_DISK to a real DOS 3.3 System Master image"; fail=$((fail + 1))
fi
[ -f tests/blocks/apple2_video_test.c ] && run apple2-video tests/blocks/apple2_video_test.c
exit $fail
