#!/usr/bin/env python3
"""Writes src/chips/mos6581_waves.c: the SID's combined waveforms as sampled from real chips.

The samples are reSID's (wave6581__ST.dat and the other seven files): OSC3 read back from a
6581 and an 8580 with each combination of triangle, sawtooth and pulse selected, FREQ = 0x1000,
one 8-bit sample per step of the upper 12 bits of the accumulator. reSID is Dag Lem's, GPL
version 2 or later; its files stay outside this repository and are read from RESID_DIR (default
/home/user/dev/vendor/resid, a checkout of https://github.com/libsidplayfp/resid).

    gen_mos6581_waves.py [RESID_DIR] > src/chips/mos6581_waves.c
"""
import os
import sys

WAVES = ["_ST", "P_T", "PS_", "PST"]          # waveform bits 3, 5, 6, 7 (pulse saw triangle)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("RESID_DIR", "/home/user/dev/vendor/resid")
    out = ["/* mos6581_waves.c - the SID's combined waveforms, sampled from real chips (OSC3).",
           " * Written by tools/gen_mos6581_waves.py from reSID's wave*.dat (reSID by Dag Lem, GPL v2",
           " * or later); do not edit. mos6581_combined[model][w][i]: model 0 = 6581, 1 = 8580; w = 0 for",
           " * sawtooth+triangle, 1 pulse+triangle, 2 pulse+sawtooth, 3 all three; i the upper 12 bits",
           " * of the accumulator. Each sample is 8 bits, as OSC3 gives it. */",
           "#include <stdint.h>", "",
           "const uint8_t mos6581_combined[2][4][4096] = {"]
    for model in ("6581", "8580"):
        out.append("  {")
        for w in WAVES:
            data = open(os.path.join(src, "wave%s_%s.dat" % (model, w)), "rb").read()
            if len(data) != 4096:
                sys.exit("wave%s_%s.dat: %d bytes, not 4096" % (model, w, len(data)))
            out.append("    { /* %s %s */" % (model, w))
            for i in range(0, 4096, 16):
                out.append("      " + ",".join("0x%02x" % b for b in data[i:i + 16]) + ",")
            out.append("    },")
        out.append("  },")
    out.append("};")
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
