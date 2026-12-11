#!/usr/bin/env python3
"""The cartridge board, simulated from its KiCad file.

The nets are read from hardware/cart/cart.kicad_pcb. Models of the two gate packages and the
two flash chips sit on those nets by pin number; the microcontroller is the firmware's own bank
logic (firmware/cart/mapper.c, compiled here) behind the pins the board gives it. The computer's
side plays bus cycles into the edge connector: it selects a window only when the cartridge says
the window is occupied (RD4, RD5), as the computer's memory decoder does.

For each cartridge type the image is a pattern, the bank register is written through $D5xx,
and bytes read back through the edge connector must be the bytes the firmware says the windows
show. A wrong wire anywhere between the fingers and the flash fails it.

usage: cart_board.py [board.kicad_pcb]"""
import ctypes, os, subprocess, sys, tempfile
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "../hardware/cart/cart.kicad_pcb")
OFF = 0xFFFFFFFF

class Mapper(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("size", ctypes.c_uint32), ("reg", ctypes.c_uint8),
                ("off", ctypes.c_bool), ("lo", ctypes.c_uint32), ("hi", ctypes.c_uint32)]

tmp = tempfile.mkdtemp()
lib = os.path.join(tmp, "mapper.so")
subprocess.check_call(["cc", "-shared", "-fPIC", "-O1", "-o", lib, os.path.join(HERE, "../firmware/cart/mapper.c")])
fw = ctypes.CDLL(lib)
fw.cart_mapper_name.restype = ctypes.c_char_p

board = pcbnew.LoadBoard(BOARD)
PIN = {}                                    # (ref, pad) -> net
for fp in board.GetFootprints():
    for pad in fp.Pads():
        if pad.GetNumber(): PIN[(fp.GetReference(), pad.GetNumber())] = pad.GetNetname()

EDGE = {"S4_N": "1", "A3": "2", "A2": "3", "A1": "4", "A0": "5", "D4": "6", "D5": "7", "D2": "8", "D1": "9",
        "D0": "10", "D6": "11", "S5_N": "12", "RD5": "14", "CCTL_N": "15", "RD4": "A", "A4": "C", "A5": "D",
        "A6": "E", "A7": "F", "A8": "H", "A9": "J", "A12": "K", "D3": "L", "D7": "M", "A11": "N", "A10": "P",
        "RW": "R", "PHI2": "S"}
edge = lambda sig: PIN[("J1", EDGE[sig])]
# RP2350B: GPIO number -> package pin (from the KiCad symbol)
GPIO = {0: 77, 1: 78, 2: 79, 3: 80, 4: 1, 5: 2, 6: 3, 7: 4, 8: 6, 9: 7, 10: 8, 11: 9, 12: 11, 13: 12, 14: 13,
        15: 14, 16: 16, 17: 17, 18: 18, 19: 19, 20: 20, 21: 21, 22: 22, 24: 25, 25: 26, 26: 27, 27: 28, 28: 36,
        29: 37, 30: 38, 31: 39, 32: 40}
gp = lambda n: PIN[("U1", str(GPIO[n]))]
FLASH = {"A": [12, 11, 10, 9, 8, 7, 6, 5, 27, 26, 23, 25, 4, 28, 29, 3, 2, 30, 1],
         "D": [13, 14, 15, 17, 18, 19, 20, 21], "CE": 22, "OE": 24, "WE": 31}

class Sim:
    def __init__(self, mtype, size):
        self.image = bytes((i * 7 + (i >> 13) * 31 + (i >> 8)) & 0xFF for i in range(size))
        self.m = Mapper()
        fw.cart_mapper_init(ctypes.byref(self.m), mtype, size)
        self.host = {}                      # nets the computer drives
        self.writes = 0

    def settle(self):
        """Resolve every net. Returns {net: 0/1}; a net nobody drives reads as its pull."""
        v = dict(self.host)
        v.setdefault(PIN[("R10", "1")] if PIN[("R10", "2")] == "+3V3" else PIN[("R10", "2")], 1)   # WREN_N pull-up
        m = self.m
        for _ in range(8):
            before = dict(v)
            g = lambda net: v.get(net, 1)
            # microcontroller outputs: window flags, and the bank for whichever window is addressed
            v[gp(21)] = int(m.lo != OFF)
            v[gp(22)] = int(m.hi != OFF)
            base = m.lo if g(gp(19)) == 0 else m.hi
            if base == OFF: base = 0
            bank = base >> 13
            for i in range(6): v[gp(24 + i)] = (bank >> i) & 1
            v[gp(30)] = (bank >> 6) & 1
            v[gp(31)] = 1 - ((bank >> 6) & 1)
            v[gp(32)] = 1                   # flash writes not allowed
            # gates, by package pin
            for ref, fn in (("U5", lambda a, b: 1 - (a & b)), ("U6", lambda a, b: a | b)):
                for a, b, y in ((1, 2, 3), (4, 5, 6), (9, 10, 8), (12, 13, 11)):
                    v[PIN[(ref, str(y))]] = fn(g(PIN[(ref, str(a))]), g(PIN[(ref, str(b))]))
            # flash chips
            for ref, half in (("U3", 0), ("U4", 1)):
                p = lambda n: PIN[(ref, str(n))]
                if g(p(FLASH["CE"])) == 0 and g(p(FLASH["OE"])) == 0:
                    addr = sum(g(p(n)) << i for i, n in enumerate(FLASH["A"]))
                    off = half * 0x80000 + addr
                    byte = self.image[off] if off < len(self.image) else 0xFF
                    for i, n in enumerate(FLASH["D"]):
                        net = p(n)
                        if net in self.host: raise AssertionError("bus fight on " + net)
                        v[net] = (byte >> i) & 1
                if g(p(FLASH["CE"])) == 0 and g(p(FLASH["WE"])) == 0: self.writes += 1
            if v == before: return v
        raise AssertionError("the board does not settle")

    def cycle(self, addr, write=None):
        """One bus cycle. Returns the byte on the data bus at the end of PHI2 (None if floating)."""
        h = self.host = {}
        for i in range(13): h[edge("A%d" % i)] = (addr >> i) & 1
        h[edge("RW")] = 0 if write is not None else 1
        h[edge("PHI2")] = 0
        h[edge("S4_N")] = h[edge("S5_N")] = h[edge("CCTL_N")] = 1
        v = self.settle()
        # the computer's decoder: a window is selected only if the cartridge claims it
        h[edge("S4_N")] = 0 if (0x8000 <= addr < 0xA000 and v[edge("RD4")]) else 1
        h[edge("S5_N")] = 0 if (0xA000 <= addr < 0xC000 and v[edge("RD5")]) else 1
        h[edge("CCTL_N")] = 0 if 0xD500 <= addr < 0xD600 else 1
        if write is not None:
            for i in range(8): h[edge("D%d" % i)] = (write >> i) & 1
        h[edge("PHI2")] = 1
        v = self.settle()
        if h[edge("CCTL_N")] == 0:          # the microcontroller sees the access on its own pins
            a = sum(v.get(gp(8 + i), 1) << i for i in range(8))
            d = ctypes.c_uint8(sum(v.get(gp(i), 1) << i for i in range(8)))
            fw.cart_mapper_cctl(ctypes.byref(self.m), a, ctypes.byref(d), v[gp(17)] == 0)
        nets = [edge("D%d" % i) for i in range(8)]
        byte = None if any(n not in v for n in nets) else sum(v[n] << i for i, n in enumerate(nets))
        self.host[edge("PHI2")] = 0
        self.settle()
        return byte

    def expect(self, addr):
        base = self.m.lo if addr < 0xA000 else self.m.hi
        return None if base == OFF else self.image[base + (addr & 0x1FFF)]

TYPES = [(1, 0x2000), (2, 0x4000), (3, 0x20000), (4, 0x100000), (5, 0x20000), (5, 0x100000), (6, 0x80000),
         (7, 0x100000), (8, 0x80000), (9, 0x100000), (10, 0x10000), (11, 0x10000)]
ADDRS = [0x8000, 0x8001, 0x8155, 0x9AAA, 0x9FFF, 0xA000, 0xA002, 0xB555, 0xBFFC, 0xBFFF]
fail = 0
for mtype, size in TYPES:
    s = Sim(mtype, size)
    name = "%s, %dK" % (fw.cart_mapper_name(mtype).decode(), size // 1024)
    reads = bad = 0
    steps = [None] + [(0xD500 + a, d) for a, d in ((0, 0), (1, 1), (5, 5), (0x7F, 0x7F), (0x3F, 0x3F), (0x10, 0x10),
                                                 (0, 0x80), (2, 2), (0x80, 0x25), (0, 0x45), (0, 0x1F), (0, 0x3F),
                                                 (0xD5, 0), (0xD0, 0), (0xD8, 0), (0xD7, 0), (0x71, 0), (0x7C, 0),
                                                 (0x76, 0))]
    for step in steps:
        if step: s.cycle(step[0], write=step[1])
        for a in ADDRS:
            got, want = s.cycle(a), s.expect(a)
            reads += 1
            if got != want:
                bad += 1
                if bad <= 3: print("   $%04X after %s: board %s, firmware says %s" % (
                    a, "$%04X<-$%02X" % step if step else "power-on", got, want))
    if s.writes: bad += 1; print("   %d flash write strobes with writes not allowed" % s.writes)
    print("%s  %s   (%d reads through the edge connector)" % ("FAIL" if bad else "PASS", name, reads))
    fail += 1 if bad else 0
sys.exit(1 if fail else 0)
