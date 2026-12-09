#!/usr/bin/env python3
"""Small two-pass 6502 assembler for the firmware in this repository.

Syntax:
    label:              a label (labels starting with '.' or '@' are local to the last global label)
    NAME = expr         a constant
    .org expr           set the location counter
    .byte expr, ...     bytes (strings in double quotes are allowed)
    .word expr, ...     little-endian words
    .fill count, value  repeated bytes
    .align n[, value]   pad to a multiple of n
    ; comment

Operands: #imm, zp/abs (zero page chosen when the value fits and the opcode has a zp form;
!expr forces absolute),
zp,X  abs,X  abs,Y  (zp,X)  (zp),Y  (abs)  A (accumulator) and relative branches.
Expressions: numbers ($hex, %bin, decimal, 'c'), labels, *, + - * / & | ^ << >>, unary
- ~ < (low byte) > (high byte), parentheses.

Usage: asm6502.py source.asm out.bin --origin 0x0800 --size 2048 [--fill 0xFF] [--listing out.lst]
"""
import argparse
import re
import sys

OPS = {
    "ADC": {"imm": 0x69, "zp": 0x65, "zpx": 0x75, "abs": 0x6D, "absx": 0x7D, "absy": 0x79, "indx": 0x61, "indy": 0x71},
    "AND": {"imm": 0x29, "zp": 0x25, "zpx": 0x35, "abs": 0x2D, "absx": 0x3D, "absy": 0x39, "indx": 0x21, "indy": 0x31},
    "ASL": {"acc": 0x0A, "zp": 0x06, "zpx": 0x16, "abs": 0x0E, "absx": 0x1E},
    "BCC": {"rel": 0x90}, "BCS": {"rel": 0xB0}, "BEQ": {"rel": 0xF0}, "BMI": {"rel": 0x30},
    "BNE": {"rel": 0xD0}, "BPL": {"rel": 0x10}, "BVC": {"rel": 0x50}, "BVS": {"rel": 0x70},
    "BIT": {"zp": 0x24, "abs": 0x2C},
    "BRK": {"imp": 0x00}, "CLC": {"imp": 0x18}, "CLD": {"imp": 0xD8}, "CLI": {"imp": 0x58},
    "CLV": {"imp": 0xB8},
    "CMP": {"imm": 0xC9, "zp": 0xC5, "zpx": 0xD5, "abs": 0xCD, "absx": 0xDD, "absy": 0xD9, "indx": 0xC1, "indy": 0xD1},
    "CPX": {"imm": 0xE0, "zp": 0xE4, "abs": 0xEC},
    "CPY": {"imm": 0xC0, "zp": 0xC4, "abs": 0xCC},
    "DEC": {"zp": 0xC6, "zpx": 0xD6, "abs": 0xCE, "absx": 0xDE},
    "DEX": {"imp": 0xCA}, "DEY": {"imp": 0x88},
    "EOR": {"imm": 0x49, "zp": 0x45, "zpx": 0x55, "abs": 0x4D, "absx": 0x5D, "absy": 0x59, "indx": 0x41, "indy": 0x51},
    "INC": {"zp": 0xE6, "zpx": 0xF6, "abs": 0xEE, "absx": 0xFE},
    "INX": {"imp": 0xE8}, "INY": {"imp": 0xC8},
    "JMP": {"abs": 0x4C, "ind": 0x6C}, "JSR": {"abs": 0x20},
    "LDA": {"imm": 0xA9, "zp": 0xA5, "zpx": 0xB5, "abs": 0xAD, "absx": 0xBD, "absy": 0xB9, "indx": 0xA1, "indy": 0xB1},
    "LDX": {"imm": 0xA2, "zp": 0xA6, "zpy": 0xB6, "abs": 0xAE, "absy": 0xBE},
    "LDY": {"imm": 0xA0, "zp": 0xA4, "zpx": 0xB4, "abs": 0xAC, "absx": 0xBC},
    "LSR": {"acc": 0x4A, "zp": 0x46, "zpx": 0x56, "abs": 0x4E, "absx": 0x5E},
    "NOP": {"imp": 0xEA},
    "ORA": {"imm": 0x09, "zp": 0x05, "zpx": 0x15, "abs": 0x0D, "absx": 0x1D, "absy": 0x19, "indx": 0x01, "indy": 0x11},
    "PHA": {"imp": 0x48}, "PHP": {"imp": 0x08}, "PLA": {"imp": 0x68}, "PLP": {"imp": 0x28},
    "ROL": {"acc": 0x2A, "zp": 0x26, "zpx": 0x36, "abs": 0x2E, "absx": 0x3E},
    "ROR": {"acc": 0x6A, "zp": 0x66, "zpx": 0x76, "abs": 0x6E, "absx": 0x7E},
    "RTI": {"imp": 0x40}, "RTS": {"imp": 0x60},
    "SBC": {"imm": 0xE9, "zp": 0xE5, "zpx": 0xF5, "abs": 0xED, "absx": 0xFD, "absy": 0xF9, "indx": 0xE1, "indy": 0xF1},
    "SEC": {"imp": 0x38}, "SED": {"imp": 0xF8}, "SEI": {"imp": 0x78},
    "STA": {"zp": 0x85, "zpx": 0x95, "abs": 0x8D, "absx": 0x9D, "absy": 0x99, "indx": 0x81, "indy": 0x91},
    "STX": {"zp": 0x86, "zpy": 0x96, "abs": 0x8E},
    "STY": {"zp": 0x84, "zpx": 0x94, "abs": 0x8C},
    "TAX": {"imp": 0xAA}, "TAY": {"imp": 0xA8}, "TSX": {"imp": 0xBA}, "TXA": {"imp": 0x8A},
    "TXS": {"imp": 0x9A}, "TYA": {"imp": 0x98},
}
SIZE = {"imp": 1, "acc": 1, "imm": 2, "zp": 2, "zpx": 2, "zpy": 2, "indx": 2, "indy": 2, "rel": 2,
        "abs": 3, "absx": 3, "absy": 3, "ind": 3}
# 6502 base cycle counts, for the listing (page-cross and branch-taken extras not included)
CYCLES = {}
for _m, _modes in OPS.items():
    for _mode, _op in _modes.items():
        CYCLES[_op] = {"imp": 2, "acc": 2, "imm": 2, "zp": 3, "zpx": 4, "zpy": 4, "abs": 4, "absx": 4,
                       "absy": 4, "indx": 6, "indy": 5, "rel": 2, "ind": 5}[_mode]
for _op, _c in {0x00: 7, 0x08: 3, 0x28: 4, 0x48: 3, 0x68: 4, 0x20: 6, 0x60: 6, 0x40: 6, 0x4C: 3,
                0x06: 5, 0x16: 6, 0x0E: 6, 0x1E: 7, 0x26: 5, 0x36: 6, 0x2E: 6, 0x3E: 7,
                0x46: 5, 0x56: 6, 0x4E: 6, 0x5E: 7, 0x66: 5, 0x76: 6, 0x6E: 6, 0x7E: 7,
                0xC6: 5, 0xD6: 6, 0xCE: 6, 0xDE: 7, 0xE6: 5, 0xF6: 6, 0xEE: 6, 0xFE: 7,
                0x9D: 5, 0x99: 5, 0x91: 6}.items():
    CYCLES[_op] = _c


class AsmError(Exception):
    pass


def tokenize(expr):
    return re.findall(r"\$[0-9A-Fa-f]+|%[01]+|\d+|'.'|[A-Za-z_.@][A-Za-z0-9_.@]*|<<|>>|[-+*/&|^~<>()]", expr)


class Expr:
    def __init__(self, asm, text, final):
        self.asm, self.toks, self.pos, self.final = asm, tokenize(text), 0, final
        joined = "".join(self.toks)
        if joined.replace(" ", "") != text.replace(" ", ""):
            raise AsmError(f"cannot parse expression '{text}'")

    def peek(self):
        return self.toks[self.pos] if self.pos < len(self.toks) else None

    def take(self):
        t = self.peek()
        self.pos += 1
        return t

    def parse(self):
        v = self.binary(0)
        if self.peek() is not None:
            raise AsmError(f"unexpected '{self.peek()}'")
        return v

    PREC = [("|",), ("^",), ("&",), ("<<", ">>"), ("+", "-"), ("*", "/")]

    def binary(self, level):
        if level == len(self.PREC):
            return self.unary()
        v = self.binary(level + 1)
        while self.peek() in self.PREC[level]:
            op = self.take()
            r = self.binary(level + 1)
            v = {"|": v | r, "^": v ^ r, "&": v & r, "<<": v << r, ">>": v >> r,
                 "+": v + r, "-": v - r, "*": v * r, "/": v // r if r else 0}[op]
        return v

    def unary(self):
        t = self.take()
        if t is None:
            raise AsmError("missing operand")
        if t == "-":
            return -self.unary()
        if t == "~":
            return ~self.unary() & 0xFFFF
        if t == "<":
            return self.unary() & 0xFF
        if t == ">":
            return (self.unary() >> 8) & 0xFF
        if t == "(":
            v = self.binary(0)
            if self.take() != ")":
                raise AsmError("missing ')'")
            return v
        if t == "*":
            return self.asm.pc
        if t.startswith("$"):
            return int(t[1:], 16)
        if t.startswith("%"):
            return int(t[1:], 2)
        if t.startswith("'"):
            return ord(t[1])
        if t.isdigit():
            return int(t)
        name = self.asm.qualify(t)
        if name in self.asm.symbols:
            return self.asm.symbols[name]
        if self.final:
            raise AsmError(f"undefined symbol '{t}'")
        self.asm.unresolved = True
        return 0xFFFF   # forward reference: assume absolute size in pass 1


class Assembler:
    def __init__(self, origin, size, fill):
        self.origin, self.size, self.fill = origin, size, fill
        self.symbols = {}
        self.global_label = ""

    def qualify(self, name):
        return self.global_label + name if name[0] in ".@" else name

    def value(self, text, final):
        self.unresolved = False
        return Expr(self, text.strip(), final).parse()

    def operand(self, mnem, text, final):
        modes = OPS[mnem]
        t = text.strip()
        force_abs = t.startswith("!")          # !expr forces absolute addressing
        if force_abs:
            t = t[1:].strip()
        if not t:
            return ("imp" if "imp" in modes else "acc"), None
        if t.upper() == "A" and "acc" in modes:
            return "acc", None
        if "rel" in modes:
            return "rel", self.value(t, final)
        if t.startswith("#"):
            return "imm", self.value(t[1:], final) & 0xFF
        m = re.fullmatch(r"\((.*),\s*[Xx]\s*\)", t)
        if m:
            return "indx", self.value(m.group(1), final)
        m = re.fullmatch(r"\((.*)\)\s*,\s*[Yy]", t)
        if m:
            return "indy", self.value(m.group(1), final)
        m = re.fullmatch(r"\((.*)\)", t)
        if m and "ind" in modes:
            return "ind", self.value(m.group(1), final)
        m = re.fullmatch(r"(.*),\s*([XxYy])", t)
        if m:
            v = self.value(m.group(1), final)
            r = m.group(2).lower()
            zp_mode, abs_mode = "zp" + r, "abs" + r
            if v < 0x100 and not self.unresolved and not force_abs and zp_mode in modes:
                return zp_mode, v
            if abs_mode in modes:
                return abs_mode, v
            return zp_mode, v
        v = self.value(t, final)
        if v < 0x100 and not self.unresolved and not force_abs and "zp" in modes:
            return "zp", v
        return "abs", v

    def run(self, lines, final):
        self.pc = self.origin
        self.global_label = ""
        out = {}
        listing = []
        for lineno, raw in enumerate(lines, 1):
            line = raw.split(";", 1)[0].rstrip()
            try:
                start = self.pc
                emitted = self.line(line, final, out)
                if final and line.strip():
                    listing.append((start, emitted, raw.rstrip()))
            except AsmError as e:
                raise AsmError(f"line {lineno}: {e}\n    {raw.rstrip()}") from None
        return out, listing

    def emit(self, out, byte):
        out[self.pc] = byte & 0xFF
        self.pc += 1

    def line(self, line, final, out):
        emitted = []
        m = re.match(r"\s*([A-Za-z_.@][A-Za-z0-9_.@]*):(.*)$", line)
        if m:
            name = m.group(1)
            if name[0] not in ".@":
                self.global_label = name
            full = self.qualify(name)
            if not final and full in self.symbols and self.symbols[full] != self.pc:
                if getattr(self, "pass_defined", {}).get(full):
                    raise AsmError(f"duplicate label '{name}'")
            self.symbols[full] = self.pc
            self.pass_defined = getattr(self, "pass_defined", {})
            self.pass_defined[full] = True
            line = m.group(2)
        s = line.strip()
        if not s:
            return emitted
        m = re.match(r"([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.+)$", s)
        if m:
            self.symbols[m.group(1)] = self.value(m.group(2), final)
            return emitted
        parts = s.split(None, 1)
        word, rest = parts[0], parts[1] if len(parts) > 1 else ""
        w = word.lower()
        if w == ".org":
            self.pc = self.value(rest, True)
            return emitted
        if w in (".byte", ".word"):
            for item in split_args(rest):
                if item.startswith('"'):
                    for ch in item[1:-1]:
                        emitted.append(ord(ch))
                        self.emit(out, ord(ch))
                    continue
                v = self.value(item, final)
                if w == ".byte":
                    emitted.append(v & 0xFF)
                    self.emit(out, v)
                else:
                    emitted += [v & 0xFF, (v >> 8) & 0xFF]
                    self.emit(out, v)
                    self.emit(out, v >> 8)
            return emitted
        if w == ".fill":
            a = split_args(rest)
            n = self.value(a[0], True)
            v = self.value(a[1], final) if len(a) > 1 else 0
            for _ in range(n):
                self.emit(out, v)
            return emitted
        if w == ".align":
            a = split_args(rest)
            n = self.value(a[0], True)
            v = self.value(a[1], final) if len(a) > 1 else self.fill
            while self.pc % n:
                self.emit(out, v)
            return emitted
        mnem = word.upper()
        if mnem not in OPS:
            raise AsmError(f"unknown instruction '{word}'")
        mode, v = self.operand(mnem, rest, final)
        op = OPS[mnem][mode]
        bytes_ = [op]
        if mode == "rel":
            off = v - (self.pc + 2)
            if final and not -128 <= off <= 127:
                raise AsmError(f"branch out of range ({off})")
            bytes_.append(off & 0xFF)
        elif SIZE[mode] == 2:
            if final and v > 0xFF and mode != "imm":
                raise AsmError(f"operand ${v:X} does not fit zero page")
            bytes_.append(v & 0xFF)
        elif SIZE[mode] == 3:
            bytes_ += [v & 0xFF, (v >> 8) & 0xFF]
        for b in bytes_:
            self.emit(out, b)
        return bytes_


def split_args(text):
    out, cur, q = [], "", False
    for ch in text:
        if ch == '"':
            q = not q
        if ch == "," and not q:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def assemble(source, origin, size, fill=0xFF):
    lines = source.splitlines()
    asm = Assembler(origin, size, fill)
    for _ in range(3):                       # settle label addresses (zp vs abs sizes)
        asm.pass_defined = {}
        asm.run(lines, False)
    asm.pass_defined = {}
    out, listing = asm.run(lines, True)
    image = bytearray([fill] * size)
    for addr, b in out.items():
        if not origin <= addr < origin + size:
            raise AsmError(f"code at ${addr:04X} is outside ${origin:04X}-${origin + size - 1:04X}")
        image[addr - origin] = b
    return bytes(image), asm.symbols, listing


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source")
    ap.add_argument("output")
    ap.add_argument("--origin", type=lambda x: int(x, 0), required=True)
    ap.add_argument("--size", type=lambda x: int(x, 0), required=True)
    ap.add_argument("--fill", type=lambda x: int(x, 0), default=0xFF)
    ap.add_argument("--listing")
    a = ap.parse_args()
    try:
        image, symbols, listing = assemble(open(a.source).read(), a.origin, a.size, a.fill)
    except AsmError as e:
        sys.exit(f"{a.source}: {e}")
    open(a.output, "wb").write(image)
    if a.listing:
        with open(a.listing, "w") as f:
            for addr, b, text in listing:
                cyc = f"{CYCLES.get(b[0], ''):>2}" if b and len(b) <= 3 and b[0] in CYCLES and not text.strip().startswith(".") else "  "
                f.write(f"{addr:04X}  {' '.join(f'{x:02X}' for x in b[:3]):<9} {cyc}  {text}\n")
            f.write("\nSymbols:\n")
            for k, v in sorted(symbols.items(), key=lambda kv: kv[1]):
                f.write(f"  {v:04X}  {k}\n")


if __name__ == "__main__":
    main()
