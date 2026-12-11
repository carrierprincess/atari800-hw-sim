#!/bin/bash
# Each board the simulator runs is compiled from a table generated from the board file under
# hardware/. This regenerates every table and compares it with the one in src/, so a board file
# and the nets the simulator runs cannot drift apart unnoticed.
#
# Not covered: the Atari 800 and the 810 (their tables come from tools/gen_atari800_board.py,
# not from a board file) and the cartridge (tests/cart_board.py simulates it from its board).
cd "$(dirname "$0")/.."
OUT=$(mktemp -d /tmp/fujibench-boards.XXXXXX)
fail=0
check() { # name, table in src, board file, symbol, generator options...
    local name=$1 table=$2 board=$3; shift 3
    if python3 tools/gen_board_from_kicad.py "$board" "$@" > "$OUT/$name.c" 2> "$OUT/$name.log" &&
       cmp -s "$OUT/$name.c" "$table"
    then echo "PASS  board-table $name"
    else echo "FAIL  board-table $name   ($table differs from $board; see $OUT/$name.c)"
         diff "$OUT/$name.c" "$table" | head -6; fail=$((fail + 1)); fi
}
check atari800xl src/blocks/atari800/atari800xl_board_data.c hardware/atari800xl/atari800xl.kicad_pcb bd_atari800xl \
    --title "ATARI 800XL MAIN BOARD (C061852)" --y0 40 --top-margin 14 --no-net-ref NF
check atari130xe src/blocks/atari800/atari130xe_board_data.c hardware/atari130xe/atari130xe.kicad_pcb bd_atari130xe \
    --title "ATARI 130XE MAIN BOARD (C070067)" --y0 40 --top-margin 14
check vbxe21 src/vbxe_board_data.c hardware/vbxe21/vbxe21.kicad_pcb bd_vbxe \
    --title "VIDEOBOARD XE 2.1" --ref-prefix VB_
check fujinet src/blocks/fujinet/board_data.c hardware/fujinet/fujinet.kicad_pcb bd_fujinet \
    --title "FUJINET (FN32ROV 1.7.1)" --ref-prefix FN_ --net-prefix 'FN$'
check fujinet-apple2 src/blocks/fujinet_a2/board_data.c hardware/fujinet-apple2/fujinet-apple2.kicad_pcb bd_fujinet_a2 \
    --title "FUJIAPPLE (REV 1.1)" --ref-prefix FA_ --net-prefix 'FA$'
check apple2 src/blocks/apple2/board_data.c hardware/apple2/apple2.kicad_pcb bd_apple2 \
    --title "APPLE II MAIN BOARD (REV 0)"
check c64 src/blocks/c64/board_data.c hardware/c64/c64.kicad_pcb bd_c64 \
    --title "COMMODORE 64 MAIN BOARD (250469)" --ref-prefix C64_ --net-prefix 'C64$'
python3 tools/gen_atarist_board.py > "$OUT/atarist.c" 2> "$OUT/atarist.log" && cmp -s "$OUT/atarist.c" src/blocks/atarist/board_data.c && echo "PASS  board-table atarist" || { echo "FAIL  board-table atarist   (src/blocks/atarist/board_data.c differs from hardware/atarist/atarist.kicad_pcb)"; fail=$((fail + 1)); }
[ $fail = 0 ] && echo "Summary: all board tables match their board files" || echo "Summary: $fail board table(s) differ"
exit $fail
