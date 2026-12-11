#!/bin/bash
# Builds tests/blocks/mos6581_resid_ref.cc beside reSID, as libsidplayfp and VICE build reSID
# (inlining, the new 8580 filter): tests/resid_ref_build.sh <dir> makes <dir>/ref_prog.
# reSID (GPL) is not in this repository: RESID_DIR names a checkout (default
# /home/user/dev/vendor/resid, from https://github.com/libsidplayfp/resid). Exits non-zero, with the
# compiler's output in <dir>/resid.log, when it cannot build.
cd "$(dirname "$0")/.."
OUT=$1
RESID=${RESID_DIR:-/home/user/dev/vendor/resid}
mkdir -p "$OUT/resid"
{ cp "$RESID"/*.cc "$RESID"/*.h "$RESID"/*.dat "$RESID"/samp2src.pl "$OUT/resid/" &&
  sed -e 's/@RESID_INLINING@/1/; s/@RESID_INLINE@/inline/; s/@RESID_BRANCH_HINTS@/1/; s/@NEW_8580_FILTER@/1/' \
      -e 's/@HAVE_BOOL@/1/; s/@HAVE_BUILTIN_EXPECT@/1/; s/@HAVE_LOG1P@/1/' "$RESID/siddefs.h.in" > "$OUT/resid/siddefs.h" &&
  for d in "$OUT"/resid/*.dat; do perl "$OUT/resid/samp2src.pl" "$(basename "$d" .dat)" "$d" "${d%.dat}.h" || exit 1; done &&
  g++ -O2 -w -DVERSION='"fujibench-test"' -I"$OUT/resid" -Itests/blocks -o "$OUT/ref_prog" \
      tests/blocks/mos6581_resid_ref.cc "$OUT"/resid/{sid,voice,wave,envelope,filter8580new,dac,extfilt,pot,version}.cc; } \
    > "$OUT/resid.log" 2>&1
