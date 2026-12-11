#!/usr/bin/env python3
"""fujinet_kim1_compare.py OURS MAME_PRINTOUT MAME_RAM PROGRAM - compare the KIM-1 fed by the
FujiNet on the bench with MAME's kim1 fed the same paper tape (files as
tests/blocks/fujinet_kim1_test.c, tests/fujinet_kim1_feeder.py and tests/fujinet_kim1_referee.lua
write them; PROGRAM is the loaded file, its load address in its first two bytes).

Compared:
  - the teletype printout from the echo of the "L" to the end, byte for byte (NULs included):
    the tape as the monitor echoed it, its XOFF and "KIM", the address typed, and what the program
    printed before returning to the monitor;
  - RAM: the loaded program, its result at 0010, and the monitor's pointer at 00FA-00FB.
Not compared: what came before the "L" (the prompt after RS shows the monitor's pointer and the
byte it points at, which hold what the RAM powered up with: MAME starts its RAM at zero), and the
rest of RAM, for the same reason."""
import sys


def printout_from_l(data):
    for i, b in enumerate(data):
        if b & 0x7F == ord("L"):
            return data[i:]
    return b""


def load_ram(lines):
    ram = {}
    for line in lines:
        f = line.split()
        if not f or not all(len(x) <= 4 for x in f):
            continue
        a = int(f[0], 16)
        for i, x in enumerate(f[1:]):
            ram[a + i] = int(x, 16)
    return ram


def show(b):
    return "".join("\\r" if c == 13 else "\\n" if c == 10 else "" if c == 0 else chr(c) if 32 <= c < 127 else "\\x%02X" % c
                   for c in b)


ours_lines = open(sys.argv[1]).read().splitlines()
ours_print = bytes(int(x, 16) for x in ours_lines[0].split()[1:])
ours_ram = load_ram(ours_lines[1:])
mame_print = printout_from_l(open(sys.argv[2], "rb").read())
mame_ram = load_ram(open(sys.argv[3]).read().splitlines())
prog = open(sys.argv[4], "rb").read()
base = prog[0] | prog[1] << 8
addrs = [0x10, 0xFA, 0xFB] + list(range(base, base + len(prog) - 2))

bad = []
if ours_print != mame_print:
    n = next((i for i in range(min(len(ours_print), len(mame_print))) if ours_print[i] != mame_print[i]),
             min(len(ours_print), len(mame_print)))
    bad.append("printout differs at byte %d (ours %d bytes, MAME %d)\n  ours: %s\n  MAME: %s" %
               (n, len(ours_print), len(mame_print), show(ours_print[n:n + 60]), show(mame_print[n:n + 60])))
for a in addrs:
    if ours_ram.get(a) != mame_ram.get(a):
        bad.append("%04X: ours %s, MAME %s" % (a, ours_ram.get(a), mame_ram.get(a)))
for b in bad:
    print(b)
print("compared %d printout bytes and %d RAM bytes: %d differences; result at 0010 = %02X (MAME %02X); printout: %s" %
      (len(ours_print), len(addrs), len(bad), ours_ram[0x10], mame_ram[0x10], show(ours_print[-40:])))
sys.exit(1 if bad else 0)
