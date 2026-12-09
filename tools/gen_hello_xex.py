#!/usr/bin/env python3
"""Generate carts/hello800.xex - a small 6502 Atari DOS binary load program
that prints 'HELLO FROM 48K ATARI 800 DRAM!' onto the active GR.0 screen
via the OS SAVMSC ($58/$59) screen pointer and loops cleanly.
"""
import os

# Atari internal screen codes (NOT ASCII-32.):
#   0x00..0x1F -> ASCII 32..63  (' '..'?': code = ord(c) - 32)
#   0x20..0x3F -> ASCII 64..95  ('@'..'_': code = ord(c) - 32? Wait:
#     ASCII 'A' is 65 -> 65 - 32 = 33 (0x21).
#     WAIT: why didn't `HELLO FROM 48K ATARI 800 DRAM!` print on row 0?)
def atari_screencode(ch):
    o = ord(ch)
    if 32 <= o <= 95:
        return o - 32
    if 96 <= o <= 127:
        return o
    return 0

MSG = "HELLO FROM 48K ATARI 800 DRAM!"
scodes = [atari_screencode(c) for c in MSG]

# 6502 machine code at $2000:
#   LDY #$00
# loop:
#   LDA msg,Y      ($2011,Y)
#   CMP #$FF
#   BEQ done
#   STA ($58),Y    ; SAVMSC (top-left of OS GR.0 screen RAM.)
#   INY
#   BNE loop
# done:
#   JMP done
code = bytearray([
    0xA0, 0x00,             # $2000: LDY #$00
    0xB9, 0x12, 0x20,       # $2002: LDA $2012,Y
    0xC9, 0xFF,             # $2005: CMP #$FF
    0xF0, 0x05,             # $2007: BEQ $200E
    0x91, 0x58,             # $2009: STA ($58),Y
    0xC8,                   # $200B: INY
    0xD0, 0xF4,             # $200C: BNE $2002 (-12 = 0xF4.)
    0x4C, 0x0E, 0x20,       # $200E: JMP $200E
    0xEA,                   # $2011: NOP (pad)
]) + bytearray(scodes) + bytearray([0xFF])

start_addr = 0x2000
end_addr = start_addr + len(code) - 1

xex = bytearray([0xFF, 0xFF])
# Segment 1: code at $2000..end_addr
xex += start_addr.to_bytes(2, "little") + end_addr.to_bytes(2, "little") + code
# Segment 2: RUNAD ($02E0..$02E1) = $2000
xex += (0x02E0).to_bytes(2, "little") + (0x02E1).to_bytes(2, "little") + start_addr.to_bytes(2, "little")

out_path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "carts", "hello800.xex")
with open(out_path, "wb") as f:
    f.write(xex)
print(f"Wrote {out_path} ({len(xex)} bytes)")
