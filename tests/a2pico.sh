#!/bin/bash
# The A2Pico v2.6 running softSP (src/blocks/a2pico) in slot 7 of an Apple II Plus.
#
#   board-table  src/blocks/a2pico/board_data.c is what the generator makes of
#                hardware/a2pico/a2pico.kicad_pcb
#   sn74f11      the 74F11 chip block against its data sheet's function table
#   pio          a2pico1.pio as pioasm assembles it (only when PIOASM names a pioasm binary)
#   a2pico       tests/blocks/a2pico_test.c: the SmartPort ID bytes through the slot, autostart
#                on a cold start, the card unpowered (its +5 V finger open)
#   a2pico-state the save state proof (tests/blocks/savestate_a2pico_test.c): the II Plus with the
#                card saved before its slot scan, loaded in a fresh process, into the same bench and
#                after a power cycle; every frame after must match
#   a2pico-blank the ROM image missing: tools/softsp_firmware_data.sh writes no flash, and a card
#                whose Pico has a blank flash does not answer
#
# Needs, outside the repository: the II Plus ROMs (tests/blocks/apple2_test_roms.h), and the ROM
# image softSP links in (SOFTSP_ROM, default ~/dev/vendor/ProtocolConverter/src/SoftSP-Grappler_S6.bin).
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-a2pico.XXXXXX")
inc="-Isrc -Isrc/chips -Itests/blocks"
fail=0

if python3 -I tools/gen_board_from_kicad.py hardware/a2pico/a2pico.kicad_pcb bd_a2pico --title "A2PICO V2.6" \
       --ref-prefix A2P_ --net-prefix 'A2P$' > "$OUT/board_data.c" 2> "$OUT/board.log" &&
   cmp -s "$OUT/board_data.c" src/blocks/a2pico/board_data.c
then echo "PASS  board-table a2pico   ($(cat "$OUT/board.log"))"
else echo "FAIL  board-table a2pico   (src/blocks/a2pico/board_data.c differs from the generator's)"; fail=$((fail + 1)); fi

cat > "$OUT/f11_test.c" <<'EOF'
#include <stdio.h>
#include "blocks/sn74f11/sn74f11.h"
#include "links/chip_pins.h"
int main(void) {
    static const int g[3][4] = { { 1, 2, 13, 12 }, { 3, 4, 5, 6 }, { 9, 10, 11, 8 } };
    block_t *c = sn74f11_create();
    port_t *p = &c->ports[0];
    int bad = 0;
    p->in[14] = DRV_HI; p->in[7] = DRV_LO;
    for (int i = 0; i < 3; i++)
        for (int v = 0; v < 8; v++) {                   /* function table: H only when A, B, C are all H */
            for (int k = 0; k < 3; k++) p->in[g[i][k]] = DRV_BIT(v >> k & 1);
            c->cls->settle(c);
            if (p->out[g[i][3]] != DRV_BIT(v == 7)) bad++;
        }
    p->in[1] = p->in[2] = p->in[13] = DRV_Z;            /* open TTL inputs read high */
    c->cls->settle(c);
    if (p->out[12] != DRV_HI) bad++;
    p->in[14] = DRV_Z;                                  /* no supply: nothing driven */
    c->cls->settle(c);
    for (int k = 1; k <= 14; k++) if (p->out[k] != DRV_Z) bad++;
    printf("%d wrong\n", bad);
    return bad != 0;
}
EOF
if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/f11_test" "$OUT/f11_test.c" src/blocks/sn74f11/sn74f11.c \
       src/graph/graph.c > "$OUT/f11.log" 2>&1 && "$OUT/f11_test" >> "$OUT/f11.log" 2>&1
then echo "PASS  sn74f11   ($(tail -1 "$OUT/f11.log"))"
else echo "FAIL  sn74f11   (see $OUT/f11.log)"; fail=$((fail + 1)); fi

# the PIO words in fw_softsp.c are pioasm's for the a2pico checkout's a2pico1.pio
if [ -n "${PIOASM:-}" ]; then
    A2PICO_SRC=${A2PICO_SRC:-$HOME/dev/vendor/a2pico}
    if "$PIOASM" -o c-sdk "$A2PICO_SRC/a2pico1.pio" "$OUT/a2pico1.pio.h" > "$OUT/pio.log" 2>&1 &&
       ( for prog in addr write read; do
           cmp -s <(sed -n "/^static const uint16_t ${prog}_program\[\]/,/^};/p" src/blocks/rp2040/softsp/fw_softsp.c | grep -o '0x[0-9a-f]\{4\}') \
                  <(sed -n "/ ${prog}_program_instructions\[\]/,/^};/p" "$OUT/a2pico1.pio.h" | grep -o '0x[0-9a-f]\{4\}') ||
               { echo "$prog differs" >> "$OUT/pio.log"; exit 1; }
       done )
    then echo "PASS  pio   (addr, write and read match pioasm)"
    else echo "FAIL  pio   (see $OUT/pio.log)"; fail=$((fail + 1)); fi
fi

SRC="src/blocks/apple2/apple2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c
  src/blocks/a2pico/a2pico.c src/blocks/a2pico/board_data.c src/blocks/rp2040/rp2040.c src/blocks/rp2040/softsp/fw_softsp.c
  src/pio.c src/blocks/sn74lvc245/sn74lvc245.c src/blocks/sn74f11/sn74f11.c src/chips/chip_record.c
  src/net_sim.c src/net_sim_state.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c"
build() {
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/t.o" tests/blocks/a2pico_test.c &&
    for f in src/blocks/a2pico/a2pico.c src/blocks/rp2040/rp2040.c src/blocks/rp2040/softsp/fw_softsp.c; do
        gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/check.o" "$f" || return 1
    done &&
    gcc -std=gnu11 -O2 -w $inc -o "$OUT/a2pico_test" "$OUT/t.o" $SRC -lm -lpthread
}
mkdir -p "$OUT/chips"
if build > "$OUT/build.log" 2>&1; then
    if tools/softsp_firmware_data.sh "${SOFTSP_ROM:-}" "$OUT/chips" > "$OUT/fw.log" 2>&1 &&
       A2PICO_FLASH=$(ls "$OUT"/chips/w25q16jv-*.chip) A2PICO_CASE="${A2PICO_CASE:-}" timeout 900 "$OUT/a2pico_test" > "$OUT/a2pico.out" 2>&1
    then echo "PASS  a2pico   ($(grep '^softsp_firmware_data: ROM' "$OUT/fw.log"); $(grep -E '^(id|autostart|timing|unpowered|blank)' "$OUT/a2pico.out" | tr '\n' ';'))"
    else echo "FAIL  a2pico   (see $OUT/fw.log and $OUT/a2pico.out)"; grep -E "FAIL|not run" "$OUT/a2pico.out" | head -8; fail=$((fail + 1)); fi
    if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/st.o" tests/blocks/savestate_a2pico_test.c > "$OUT/state.log" 2>&1 &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/savestate_a2pico" "$OUT/st.o" $SRC -lm -lpthread >> "$OUT/state.log" 2>&1 &&
       (cd "$OUT" && A2PICO_FLASH=$(ls "$OUT"/chips/w25q16jv-*.chip) SAVESTATE_DIR="$OUT" timeout 900 ./savestate_a2pico) > "$OUT/state.out" 2>&1
    then echo "PASS  a2pico-state   ($(grep -m1 'frames in' "$OUT/state.out"))"
    else echo "FAIL  a2pico-state   (see $OUT/state.log and $OUT/state.out)"; grep -E "FAIL|differ|refused" "$OUT/state.out" | head -8; fail=$((fail + 1)); fi
    # the ROM image missing: no flash is written, and the card's Pico keeps its blank one
    if ! tools/softsp_firmware_data.sh "$OUT/no-such-rom.bin" "$OUT/none" > "$OUT/fw-missing.log" 2>&1 &&
       [ -z "$(ls "$OUT"/none/*.chip 2>/dev/null)" ] &&
       A2PICO_FLASH="" A2PICO_CASE=blank timeout 900 "$OUT/a2pico_test" > "$OUT/blank.out" 2>&1
    then echo "PASS  a2pico-blank   ($(cat "$OUT/fw-missing.log"); $(grep '^blank' "$OUT/blank.out"))"
    else echo "FAIL  a2pico-blank   (see $OUT/fw-missing.log and $OUT/blank.out)"; fail=$((fail + 1)); fi
else
    echo "FAIL  a2pico   (does not build; see $OUT/build.log)"; head -20 "$OUT/build.log"; fail=$((fail + 2))
fi

[ $fail = 0 ] && rm -rf "$OUT"
exit $fail
