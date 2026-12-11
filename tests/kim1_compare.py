#!/usr/bin/env python3
"""kim1_compare.py OURS REF - compare the KIM-1 block's display and RAM with MAME's after the
same keys (files in the format tests/blocks/kim1_test.c and tests/kim1_referee.lua write).

Compared: the six digits' segments, the program typed in (0200-0217), its result (0010) and the
monitor's display pointer (00FA, 00FB). The rest of RAM is not compared: what a 6102 holds at
power-up is not known, and MAME starts it at zero."""
import sys


def load(path):
    digits, ram = None, {}
    for line in open(path):
        f = line.split()
        if not f:
            continue
        if f[0] == "digits":
            digits = [int(x, 16) for x in f[1:7]]
        else:
            a = int(f[0], 16)
            for i, x in enumerate(f[1:]):
                ram[a + i] = int(x, 16)
    return digits, ram


ours, ref = load(sys.argv[1]), load(sys.argv[2])
addrs = [0x10, 0xFA, 0xFB] + list(range(0x200, 0x218))
bad = []
if ours[0] != ref[0]:
    bad.append("display: ours %s, MAME %s" % (" ".join("%02X" % x for x in ours[0]), " ".join("%02X" % x for x in ref[0])))
for a in addrs:
    if ours[1].get(a) != ref[1].get(a):
        bad.append("%04X: ours %s, MAME %s" % (a, ours[1].get(a), ref[1].get(a)))
for b in bad:
    print(b)
print("compared the display and %d bytes: %d differ; display %s, result at 0010 = %02X (MAME %02X)" %
      (len(addrs), len(bad), " ".join("%02X" % x for x in ours[0]), ours[1][0x10], ref[1][0x10]))
sys.exit(1 if bad else 0)
