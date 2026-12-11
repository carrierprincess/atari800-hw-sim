#!/bin/bash
# FujiSID (hardware/fujisid): the firmware's register logic, its own SID (litesid) against reSID's
# 8580, the board's table against the KiCad board, and the board with a 6581 in its socket and
# with the socket empty, driven through its edge fingers.
#
# The litesid comparison needs reSID, outside the repository (tests/resid_ref_build.sh,
# RESID_DIR); without it the comparison cannot run: that is a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-fujisid.XXXXXX")
inc="-Isrc -Isrc/chips -Ifirmware/fujisid"
fail=0

if gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/fujisid -o "$OUT/slightsid_test" firmware/fujisid/slightsid_test.c \
       firmware/fujisid/slightsid.c > "$OUT/slightsid.log" 2>&1 && "$OUT/slightsid_test" >> "$OUT/slightsid.log" 2>&1
then echo "PASS  fujisid-registers   ($(tail -1 "$OUT/slightsid.log"))"
else echo "FAIL  fujisid-registers   (see $OUT/slightsid.log)"; fail=$((fail + 1)); fi

# reSID's 8580 on the scenes, their writes one a cycle (mos6581_scenes.h)
resid_runs() {
    mkdir -p "$OUT/ref"
    for sc in waves adsr filter; do "$OUT/ref_prog" 8580 $sc spread > "$OUT/ref/8580-$sc.bin" || return 1; done
}
if bash tests/resid_ref_build.sh "$OUT" && resid_runs &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Itests/blocks -o "$OUT/litesid_test" tests/blocks/litesid_test.c \
       firmware/fujisid/litesid.c src/chips/mos6581_waves.c -lm >> "$OUT/litesid.log" 2>&1 &&
   "$OUT/litesid_test" "$OUT/ref" > "$OUT/litesid.out" 2>&1
then echo "PASS  litesid   ($(tail -1 "$OUT/litesid.out"))"; sed '$d' "$OUT/litesid.out" | sed 's/^/     /'
else echo "FAIL  litesid   (see $OUT/resid.log, $OUT/litesid.log and $OUT/litesid.out)"; fail=$((fail + 1)); fi

if python3 -I tools/gen_board_from_kicad.py hardware/fujisid/fujisid.kicad_pcb bd_fujisid --title "FUJISID REV 0.1" \
       --ref-prefix FS_ > "$OUT/board_data.c" 2> "$OUT/board.log" &&
   cmp -s "$OUT/board_data.c" src/blocks/fujisid/board_data.c
then echo "PASS  board-table fujisid"
else echo "FAIL  board-table fujisid   (src/blocks/fujisid/board_data.c differs from the generator's)"; fail=$((fail + 1)); fi

RP_SRC="src/blocks/rp2350/rp2350.c src/blocks/rp2350/coleco/fw_fujicoleco.c src/blocks/rp2350/coleco/colmap.c
  src/blocks/rp2350/common/fujibus.c src/blocks/rp2350/common/fuji_cfg.c src/blocks/rp2350/fn2600/fw_fn2600.c src/blocks/rp2350/kim1card/fw_kim1card.c
  src/blocks/rp2350/fn5200/fw_fn5200.c src/blocks/rp2350/fn5200/a52map.c src/blocks/rp2350/fn5200/a52map_db.c src/blocks/rp2350/fn5200/fuji_load.c src/blocks/rp2350/fn5200/fuji_crc.c
  src/blocks/rp2350/fn2600/display.c src/blocks/rp2350/fn2600/vcs_render.c src/blocks/rp2350/fujisid/fw_fujisid.c firmware/fujisid/slightsid.c firmware/fujisid/litesid.c
  src/blocks/w25q16/w25q16.c src/qspi_link.c src/graph/graph.c src/graph/state.c src/chips/chip_record.c"
FS_SRC="src/blocks/fujisid/fujisid.c src/blocks/fujisid/board_data.c src/blocks/pcm5102a/pcm5102a.c src/blocks/mos6581/mos6581.c src/chips/mos6581.c
  src/chips/mos6581_waves.c src/blocks/cart/cart.c firmware/cart/mapper.c src/net_sim.c src/chips/ic_models.c
  src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c"
own="tests/blocks/fujisid_test.c src/blocks/fujisid/fujisid.c src/blocks/rp2350/fujisid/fw_fujisid.c src/blocks/mos6581/mos6581.c src/chips/mos6581.c
  src/blocks/pcm5102a/pcm5102a.c firmware/fujisid/litesid.c"
ok=1
for f in $own; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -Ifirmware/cart -c -o "$OUT/$(basename "$f" .c).o" "$f" >> "$OUT/fs.log" 2>&1 || ok=0
done
if [ $ok = 1 ] &&
   gcc -std=gnu11 -O2 -w $inc -Ifirmware/cart -o "$OUT/fs_test" tests/blocks/fujisid_test.c $FS_SRC $RP_SRC -lm -lpthread >> "$OUT/fs.log" 2>&1 &&
   timeout 600 "$OUT/fs_test" > "$OUT/fs.out" 2>&1
then echo "PASS  fujisid   ($(tail -1 "$OUT/fs.out"))"; sed '$d' "$OUT/fs.out" | sed 's/^/     /'
else echo "FAIL  fujisid   (see $OUT/fs.log and $OUT/fs.out)"; fail=$((fail + 1)); fi

[ $fail = 0 ] && rm -rf "$OUT"
exit $fail
