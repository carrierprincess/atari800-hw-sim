#!/usr/bin/env python3
"""Generate carts/fuji_demo.xex - a small audio/visual demo for a stock 48K Atari 800.

The demo takes over the hardware directly (interrupts and NMIs off) and uses no OS
calls, so it runs on any OS revision:

  * a rainbow title in ANTIC mode 7, recolored on every scanline
  * four sine-driven raster bars painted into COLBK with WSYNC
  * a fine horizontal scroller (HSCROL plus a moving LMS address)
  * a four-bar POKEY tune: arpeggio lead, plucked bass and drums

Everything is assembled here by a small two-pass 6502 assembler, so no cross
assembler is needed. Run it from anywhere; it writes carts/fuji_demo.xex.
"""
import math
import os
import re

# ---------------------------------------------------------------------------
# Minimal 6502 assembler (absolute addressing only, which is all the demo needs)
# ---------------------------------------------------------------------------
OPCODES = {
    "LDA": {"imm": 0xA9, "abs": 0xAD, "absx": 0xBD, "absy": 0xB9},
    "LDX": {"imm": 0xA2, "abs": 0xAE, "absy": 0xBE},
    "LDY": {"imm": 0xA0, "abs": 0xAC, "absx": 0xBC},
    "STA": {"abs": 0x8D, "absx": 0x9D, "absy": 0x99},
    "STX": {"abs": 0x8E},
    "STY": {"abs": 0x8C},
    "ADC": {"imm": 0x69, "abs": 0x6D, "absx": 0x7D, "absy": 0x79},
    "SBC": {"imm": 0xE9, "abs": 0xED},
    "AND": {"imm": 0x29, "abs": 0x2D},
    "ORA": {"imm": 0x09, "abs": 0x0D, "absx": 0x1D},
    "EOR": {"imm": 0x49},
    "CMP": {"imm": 0xC9, "abs": 0xCD, "absx": 0xDD},
    "CPX": {"imm": 0xE0, "abs": 0xEC},
    "CPY": {"imm": 0xC0, "abs": 0xCC},
    "INC": {"abs": 0xEE},
    "DEC": {"abs": 0xCE},
    "ASL": {"acc": 0x0A},
    "LSR": {"acc": 0x4A},
    "JMP": {"abs": 0x4C},
    "JSR": {"abs": 0x20},
}
IMPLIED = {"INX": 0xE8, "INY": 0xC8, "DEX": 0xCA, "DEY": 0x88, "TAX": 0xAA, "TAY": 0xA8,
           "TXA": 0x8A, "TYA": 0x98, "CLC": 0x18, "SEC": 0x38, "SEI": 0x78, "CLD": 0xD8,
           "RTS": 0x60, "NOP": 0xEA}
BRANCH = {"BNE": 0xD0, "BEQ": 0xF0, "BPL": 0x10, "BMI": 0x30, "BCC": 0x90, "BCS": 0xB0}


class Symbols(dict):
    """Symbol table that reads unknown names as 0 during the first pass."""
    lenient = True

    def __missing__(self, key):
        if self.lenient:
            return 0
        raise KeyError(f"undefined symbol {key}")


def assemble(source, symbols, data_blocks):
    """Assemble source text; data_blocks maps label -> bytes placed by '.data label'."""
    segments = []
    for final in (False, True):
        symbols.lenient = not final
        segments = []
        pc = None
        out = None
        for lineno, raw in enumerate(source.splitlines(), 1):
            line = raw.split(";", 1)[0].strip()
            if not line:
                continue
            m = re.match(r"^([A-Za-z_]\w*):\s*(.*)$", line)
            if m:
                symbols[m.group(1)] = pc
                line = m.group(2).strip()
                if not line:
                    continue
            ev = lambda e: int(eval(e, {"__builtins__": {}}, _Env(symbols)))
            try:
                if line.startswith(".org"):
                    pc = ev(line[4:])
                    out = bytearray()
                    segments.append((pc, out))
                    continue
                if line.startswith(".byte"):
                    vals = [ev(v) & 0xFF for v in line[5:].split(",")]
                    out += bytes(vals)
                    pc += len(vals)
                    continue
                if line.startswith(".data"):
                    blob = data_blocks[line[5:].strip()]
                    out += blob
                    pc += len(blob)
                    continue
                parts = line.split(None, 1)
                mn = parts[0].upper()
                arg = parts[1].strip() if len(parts) > 1 else ""
                if mn in IMPLIED:
                    out.append(IMPLIED[mn]); pc += 1
                elif mn in BRANCH:
                    target = ev(arg)
                    off = target - (pc + 2)
                    if final and not -128 <= off <= 127:
                        raise ValueError(f"branch out of range ({off})")
                    out += bytes([BRANCH[mn], off & 0xFF]); pc += 2
                elif mn in OPCODES:
                    table = OPCODES[mn]
                    if arg.upper() == "A":
                        out.append(table["acc"]); pc += 1
                    elif arg.startswith("#"):
                        out += bytes([table["imm"], ev(arg[1:]) & 0xFF]); pc += 2
                    else:
                        mode = "abs"
                        if re.search(r",\s*[Xx]$", arg):
                            mode, arg = "absx", arg.rsplit(",", 1)[0]
                        elif re.search(r",\s*[Yy]$", arg):
                            mode, arg = "absy", arg.rsplit(",", 1)[0]
                        v = ev(arg) & 0xFFFF
                        out += bytes([table[mode], v & 0xFF, v >> 8]); pc += 3
                else:
                    raise ValueError(f"unknown mnemonic {mn}")
            except Exception as exc:
                raise SystemExit(f"line {lineno}: {raw.strip()}: {exc}")
    return segments


class _Env(dict):
    def __init__(self, symbols):
        super().__init__()
        self.symbols = symbols

    def __missing__(self, key):
        if key == "lo":
            return _LoHi(0)
        if key == "hi":
            return _LoHi(8)
        return self.symbols[key]


class _LoHi:
    """lo(x) / hi(x): the low and high bytes of an address."""
    def __init__(self, shift):
        self.shift = shift

    def __call__(self, v):
        return (v >> self.shift) & 0xFF


# "<label" and ">label" become lo(label) / hi(label).
def _fix_lohi(src):
    return re.sub(r"([#\s,])([<>])\s*([A-Za-z_]\w*(?:\s*[+-]\s*\w+)?)", lambda m: f"{m.group(1)}{'lo' if m.group(2) == '<' else 'hi'}({m.group(3)})", src)


# ---------------------------------------------------------------------------
# Data
# ---------------------------------------------------------------------------
def screen7(text, color=0):
    """ANTIC mode 6/7 screen codes; color 0..3 selects COLPF0..COLPF3."""
    out = bytearray()
    for ch in text.upper():
        o = ord(ch)
        code = o - 32 if 32 <= o <= 95 else 0
        out.append(code | (color << 6))
    return out


def screen2(text):
    """ANTIC mode 2 screen codes (upper and lower case)."""
    out = bytearray()
    for ch in text:
        o = ord(ch)
        out.append(o - 32 if 32 <= o <= 95 else (o if 96 <= o <= 127 else 0))
    return out


TITLE = screen7("FUJIBENCH".center(20), 0)
SUBTITLE = screen7("PIN-LEVEL ATARI 800".center(20), 3)
CREDITS = screen2("fujibench.com   every chip, every pin".center(40))
SCROLL_TEXT = (
    "THIS DEMO IS RUNNING ON A SIMULATED ATARI 800 ... EVERY CHIP, EVERY PIN AND EVERY "
    "COPPER TRACE OF THE 1979 MACHINE ... THE 6502 FETCHES IT, ANTIC DRAWS IT, GTIA COLORS IT "
    "AND POKEY PLAYS IT ... PULL A CHIP AND WATCH IT FAIL, THEN PUT IT BACK ... "
    "GREETINGS TO EVERY REPAIR BENCH OUT THERE ...   "
)
SCROLL = screen7(" " * 20 + SCROLL_TEXT + " " * 24, 1)

# 64 kHz POKEY clock (NTSC): AUDF = clock / (2 f) - 1
POKEY_CLOCK = 1789773 / 28


def audf(freq):
    return max(0, min(255, round(POKEY_CLOCK / (2 * freq) - 1)))


def note(name):
    names = {"C": -9, "D": -7, "E": -5, "F": -4, "G": -2, "A": 0, "B": 2}
    semis = names[name[0]] + (1 if "#" in name else 0)
    octave = int(name[-1])
    return 440.0 * 2 ** ((semis + 12 * (octave - 4)) / 12)


CHORDS = [  # (bass, [root, third, fifth, octave])
    ("A3", ["A4", "C5", "E5", "A5"]),
    ("F3", ["F4", "A4", "C5", "F5"]),
    ("C4", ["C4", "E4", "G4", "C5"]),
    ("G3", ["G4", "B4", "D5", "G5"]),
]
ARP = [0, 1, 2, 1, 3, 2, 1, 2, 0, 1, 2, 3, 2, 1, 0, 1]
lead, bass, drum_f, drum_c = bytearray(), bytearray(), bytearray(), bytearray()
for bass_note, tones in CHORDS:
    for step in range(16):
        lead.append(audf(note(tones[ARP[step]])))
        bass.append(audf(note(bass_note)) if step % 4 == 0 or step == 14 else 0)
        if step % 8 == 0:
            drum_f.append(0xF0); drum_c.append(0xAC)   # kick: low pure tone
        elif step % 8 == 4:
            drum_f.append(0x08); drum_c.append(0x8A)   # snare: noise
        elif step % 2 == 1:
            drum_f.append(0x02); drum_c.append(0x84)   # hat: quiet high noise
        else:
            drum_f.append(0); drum_c.append(0)

SIN = bytearray(round(40.5 + 40.5 * math.sin(2 * math.pi * i / 256)) for i in range(256))
GRAD = bytearray((((i // 4) & 15) << 4) | 0x0A for i in range(256))
RAMP = [0, 2, 4, 6, 8, 10, 12, 14, 12, 10, 8, 6, 4, 2, 0, 0]
BAR_HUES = [0x40, 0xC0, 0x80, 0xF0]
BARCOL = bytearray((h | lum) if lum else 0 for h in BAR_HUES for lum in RAMP)
BAR_PHASE = bytearray([0, 40, 80, 120])

DATA = {"title": TITLE, "subtitle": SUBTITLE, "credits": CREDITS, "scrolltext": SCROLL,
        "lead": lead, "bass": bass, "drumf": drum_f, "drumc": drum_c, "sintab": SIN,
        "grad": GRAD, "barcol": BARCOL, "barphase": BAR_PHASE}

# ---------------------------------------------------------------------------
# Program
# ---------------------------------------------------------------------------
SOURCE = """
; hardware
DMACTL = $D400
CHACTL = $D401
DLISTL = $D402
DLISTH = $D403
HSCROL = $D404
VSCROL = $D405
CHBASE = $D409
WSYNC  = $D40A
VCOUNT = $D40B
NMIEN  = $D40E
COLPF0 = $D016
COLPF1 = $D017
COLPF2 = $D018
COLPF3 = $D019
COLBK  = $D01A
PRIOR  = $D01B
GRACTL = $D01D
GRAFP0 = $D00D
AUDF1  = $D200
AUDC1  = $D201
AUDF2  = $D202
AUDC2  = $D203
AUDF3  = $D204
AUDC3  = $D205
AUDCTL = $D208
SKCTL  = $D20F

; variables
t      = $0080
hs     = $0081
tick   = $0082
step   = $0083
lvol   = $0084
bvol   = $0085
dvol   = $0086
k      = $0087
cnt    = $0088
bars   = $0600            ; 128 COLBK values, one per kernel line

SPEED  = 7                ; frames per sixteenth note

        .org $2000
start:  SEI
        CLD
        LDA #0
        STA NMIEN
waitvb: LDA VCOUNT        ; switch the display during vertical blank
        CMP #124
        BNE waitvb
        LDA #0
        STA DMACTL
        STA PRIOR
        STA GRACTL
        STA VSCROL
        STA AUDCTL
        LDX #4
clrpm:  STA GRAFP0,X
        DEX
        BPL clrpm
        LDX #7
clrsnd: STA AUDF1,X
        DEX
        BPL clrsnd
        LDX #127
clrbar: STA bars,X
        DEX
        BPL clrbar
        STA t
        STA step
        STA lvol
        STA bvol
        STA dvol
        LDA #3
        STA SKCTL
        LDA #1
        STA tick
        LDA #7
        STA hs
        LDA #<dlist
        STA DLISTL
        LDA #>dlist
        STA DLISTH
        LDA #$E0
        STA CHBASE
        LDA #2
        STA CHACTL
        LDA #$98
        STA COLPF3
        LDA #$00
        STA COLPF2
        STA COLBK
        LDA #$22
        STA DMACTL

frame:  LDA VCOUNT        ; kernel starts on scanline 31
        CMP #15
        BNE frame
        LDY t
        LDX #0
kernel: LDA grad,Y
        STA WSYNC
        STA COLPF0
        LDA bars,X
        STA COLBK
        INY
        INX
        CPX #128
        BNE kernel
        STA WSYNC
        LDA #0
        STA COLBK

waitlo: LDA VCOUNT        ; the scroller line is finished below line 200
        CMP #100
        BCC waitlo

; ---- scroller
        DEC hs
        BPL scrok
        LDA #7
        STA hs
        INC dlscr+1
        BNE scrchk
        INC dlscr+2
scrchk: LDA dlscr+1
        CMP #<scrend
        BNE scrok
        LDA dlscr+2
        CMP #>scrend
        BNE scrok
        LDA #<scrolltext
        STA dlscr+1
        LDA #>scrolltext
        STA dlscr+2
scrok:  LDA hs
        STA HSCROL
        LDA t
        AND #$F0
        ORA #$0C
        STA COLPF1

; ---- music
        DEC tick
        BNE env
        LDA #SPEED
        STA tick
        LDX step
        LDA lead,X
        STA AUDF1
        LDA #$AA
        STA lvol
        LDA bass,X
        BEQ nobass
        STA AUDF2
        LDA #$A9
        STA bvol
nobass: LDA drumc,X
        BEQ nodrum
        STA dvol
        LDA drumf,X
        STA AUDF3
nodrum: INX
        TXA
        AND #63
        STA step
env:    LDA lvol
        STA AUDC1
        AND #$0F
        BEQ env2
        DEC lvol
env2:   LDA bvol
        STA AUDC2
        LDA t
        AND #1
        BNE env3
        LDA bvol
        AND #$0F
        BEQ env3
        DEC bvol
env3:   LDA dvol
        STA AUDC3
        AND #$0F
        BEQ env4
        DEC dvol
        LDA dvol
        AND #$0F
        BEQ env4
        DEC dvol
env4:

; ---- raster bars
        LDA #0
        LDX #95
clr:    STA bars+32,X
        DEX
        BPL clr
        LDA #3
        STA k
bar:    LDX k
        LDA t
        ASL A
        CLC
        ADC barphase,X
        TAY
        LDA sintab,Y
        CLC
        ADC #32
        TAX
        LDA k
        ASL A
        ASL A
        ASL A
        ASL A
        TAY
        LDA #15
        STA cnt
barlp:  LDA barcol,Y
        BEQ barskip
        STA bars,X
barskip: INX
        INY
        DEC cnt
        BNE barlp
        DEC k
        BPL bar

        INC t
        JMP frame

tables:
lead:   .data lead
bass:   .data bass
drumf:  .data drumf
drumc:  .data drumc
barphase: .data barphase
barcol: .data barcol

        .org $2800
sintab: .data sintab
grad:   .data grad

        .org $3000
dlist:  .byte $70,$70,$70
        .byte $47,<title,>title
        .byte $46,<subtitle,>subtitle
        .byte $70
        .byte $70,$70,$70,$70,$70,$70,$70,$70,$70,$70,$70,$70
        .byte $70
dlscr:  .byte $57,<scrolltext,>scrolltext
        .byte $70
        .byte $42,<credits,>credits
        .byte $41,<dlist,>dlist
title:  .data title
subtitle: .data subtitle
credits: .data credits

        .org $3200
scrolltext: .data scrolltext
scrend = scrolltext + SCROLLEND
"""


def build():
    symbols = Symbols()
    symbols["SCROLLEND"] = len(SCROLL) - 24
    src = _fix_lohi(SOURCE)
    # constant assignments: NAME = expr
    consts = []
    body = []
    for line in src.splitlines():
        m = re.match(r"^\s*([A-Za-z_]\w*)\s*=\s*(.+?)\s*(;.*)?$", line)
        if m:
            consts.append((m.group(1), m.group(2)))
        else:
            body.append(line)
    body_src = "\n".join(body)
    # Constants may refer to labels (scrend), so settle both twice.
    for _ in range(2):
        symbols.lenient = True
        for name, expr in consts:
            symbols[name] = int(eval(expr.replace("$", "0x"), {"__builtins__": {}}, _Env(symbols)))
        segments = assemble(body_src.replace("$", "0x"), symbols, DATA)

    # sanity checks for ANTIC addressing limits
    assert symbols["dlist"] >> 10 == (symbols["dlist"] + 64) >> 10, "display list crosses 1K"
    assert symbols["scrolltext"] >> 12 == (symbols["scrolltext"] + len(SCROLL)) >> 12, "scroll text crosses 4K"
    for (org, blob), nxt in zip(segments, segments[1:] + [(0x10000, b"")]):
        assert org + len(blob) <= nxt[0], f"segment ${org:04X} overlaps the next one"

    xex = bytearray([0xFF, 0xFF])
    for org, blob in segments:
        xex += org.to_bytes(2, "little") + (org + len(blob) - 1).to_bytes(2, "little") + blob
    xex += (0x02E0).to_bytes(2, "little") + (0x02E1).to_bytes(2, "little") + symbols["start"].to_bytes(2, "little")
    return xex, segments


if __name__ == "__main__":
    xex, segments = build()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_path = os.path.join(root, "carts", "fuji_demo.xex")
    with open(out_path, "wb") as f:
        f.write(xex)
    spans = ", ".join(f"${o:04X}-${o + len(b) - 1:04X}" for o, b in segments)
    print(f"Wrote {out_path} ({len(xex)} bytes; {spans})")
