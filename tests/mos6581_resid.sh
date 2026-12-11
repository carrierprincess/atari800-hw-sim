#!/bin/bash
# The SID block (src/blocks/mos6581) against reSID: tests/blocks/mos6581_test.c compares the
# chip logic with reSID's own output cycle by cycle on every scene of mos6581_scenes.h, checks it
# against the 6581 data sheet's formulas, and drives the block at its pins.
#
# Needs, outside the repository (reSID is GPL and is not shipped here):
#   RESID_DIR  a reSID checkout (default /home/user/dev/vendor/resid,
#              from https://github.com/libsidplayfp/resid); built here as libsidplayfp and VICE
#              build it (inlining, the new 8580 filter)
# Without reSID the comparison cannot run: that is a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-mos6581.XXXXXX")
RESID=${RESID_DIR:-/home/user/dev/vendor/resid}
fail=0

# the combined-waveform table in src/ is what its generator makes from reSID's samples
if python3 -I tools/gen_mos6581_waves.py "$RESID" > "$OUT/waves.c" 2> "$OUT/waves.log" &&
   cmp -s "$OUT/waves.c" src/chips/mos6581_waves.c
then echo "PASS  waves-table"
else echo "FAIL  waves-table   (src/chips/mos6581_waves.c differs from tools/gen_mos6581_waves.py on $RESID)"; fail=$((fail + 1)); fi

# reSID, built beside the reference program
mkdir -p "$OUT/resid" "$OUT/ref"
if ! { cp "$RESID"/*.cc "$RESID"/*.h "$RESID"/*.dat "$RESID"/samp2src.pl "$OUT/resid/" &&
       sed -e 's/@RESID_INLINING@/1/; s/@RESID_INLINE@/inline/; s/@RESID_BRANCH_HINTS@/1/; s/@NEW_8580_FILTER@/1/' \
           -e 's/@HAVE_BOOL@/1/; s/@HAVE_BUILTIN_EXPECT@/1/; s/@HAVE_LOG1P@/1/' "$RESID/siddefs.h.in" > "$OUT/resid/siddefs.h" &&
       for d in "$OUT"/resid/*.dat; do perl "$OUT/resid/samp2src.pl" "$(basename "$d" .dat)" "$d" "${d%.dat}.h" || exit 1; done &&
       g++ -O2 -w -DVERSION='"fujibench-test"' -I"$OUT/resid" -Itests/blocks -o "$OUT/ref_prog" \
           tests/blocks/mos6581_resid_ref.cc "$OUT"/resid/{sid,voice,wave,envelope,filter8580new,dac,extfilt,pot,version}.cc; } \
     > "$OUT/resid.log" 2>&1; then
    echo "FAIL  build reSID   (see $OUT/resid.log)"; exit 1
fi
for m in 6581 8580; do
    for s in waves adsr filter dc; do
        "$OUT/ref_prog" $m $s > "$OUT/ref/$m-$s.bin" 2>> "$OUT/resid.log" || { echo "FAIL  reSID $m $s"; fail=$((fail + 1)); }
    done
done

inc="-Isrc -Isrc/chips -Itests/blocks"
SRC="src/blocks/mos6581/mos6581.c src/chips/mos6581.c src/chips/mos6581_waves.c src/graph/graph.c src/graph/state.c"
if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -o "$OUT/mos6581_test" tests/blocks/mos6581_test.c $SRC -lm -lpthread \
       > "$OUT/build.log" 2>&1 &&
   "$OUT/mos6581_test" "$OUT/ref" > "$OUT/mos6581.out" 2>&1
then echo "PASS  mos6581   ($(tail -1 "$OUT/mos6581.out"))"
else echo "FAIL  mos6581   (see $OUT/build.log and $OUT/mos6581.out)"; fail=$((fail + 1)); fi
sed 's/^/      /' "$OUT/mos6581.out" 2>/dev/null | grep -v "^      FAIL" | head -40
grep "^FAIL" "$OUT/mos6581.out" 2>/dev/null | head -20

[ $fail -eq 0 ] && rm -rf "$OUT"
exit $fail
