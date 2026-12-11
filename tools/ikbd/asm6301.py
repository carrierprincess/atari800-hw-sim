#!/usr/bin/env python3
"""asm6301.py - a small assembler for the Hitachi HD6301V1.

The op codes and addressing modes are those of tables 3-2-1 to 3-2-5 of the HD6301V1 user's
manual (Hitachi HD6301/HD6303 Series Handbook, 1989). It makes the 4096 byte mask ROM image of
$F000-$FFFF (unused bytes $FF).

  asm6301.py SOURCE -o ROM.bin [-l LISTING]

Source lines:  [label[:]] [op [operands]] [; comment]     a line starting with * is a comment
  operands:    #expr  expr  <expr (direct)  >expr (extended)  expr,X  #imm,addr  #imm,off,X
  directives:  ORG expr   name EQU expr   FCB expr,...   FDB expr,...   FCC "text"   RMB n
               CHECKSUM   (one byte that makes the 8-bit sum of the whole image zero)
  expressions: Python operators over numbers ($hex, %binary, decimal, 'c'), symbols and *
               (the address of the line).
"""
import re
import sys

INHERENT = {
    'NOP': 0x01, 'LSRD': 0x04, 'ASLD': 0x05, 'LSLD': 0x05, 'TAP': 0x06, 'TPA': 0x07, 'INX': 0x08,
    'DEX': 0x09, 'CLV': 0x0A, 'SEV': 0x0B, 'CLC': 0x0C, 'SEC': 0x0D, 'CLI': 0x0E, 'SEI': 0x0F,
    'SBA': 0x10, 'CBA': 0x11, 'TAB': 0x16, 'TBA': 0x17, 'XGDX': 0x18, 'DAA': 0x19, 'SLP': 0x1A,
    'ABA': 0x1B, 'TSX': 0x30, 'INS': 0x31, 'PULA': 0x32, 'PULB': 0x33, 'DES': 0x34, 'TXS': 0x35,
    'PSHA': 0x36, 'PSHB': 0x37, 'PULX': 0x38, 'RTS': 0x39, 'ABX': 0x3A, 'RTI': 0x3B, 'PSHX': 0x3C,
    'MUL': 0x3D, 'WAI': 0x3E, 'SWI': 0x3F,
}
UNARY = {'NEG': 0x0, 'COM': 0x3, 'LSR': 0x4, 'ROR': 0x6, 'ASR': 0x7, 'ASL': 0x8, 'LSL': 0x8,
         'ROL': 0x9, 'DEC': 0xA, 'INC': 0xC, 'TST': 0xD, 'CLR': 0xF}
for name, k in UNARY.items():
    INHERENT[name + 'A'] = 0x40 + k
    INHERENT[name + 'B'] = 0x50 + k
BRANCH = {'BRA': 0x20, 'BRN': 0x21, 'BHI': 0x22, 'BLS': 0x23, 'BCC': 0x24, 'BHS': 0x24,
          'BCS': 0x25, 'BLO': 0x25, 'BNE': 0x26, 'BEQ': 0x27, 'BVC': 0x28, 'BVS': 0x29,
          'BPL': 0x2A, 'BMI': 0x2B, 'BGE': 0x2C, 'BLT': 0x2D, 'BGT': 0x2E, 'BLE': 0x2F, 'BSR': 0x8D}
BITOPS = {'AIM': 0x61, 'OIM': 0x62, 'EIM': 0x65, 'TIM': 0x6B}       # index; direct is +$10

# memory instructions: name -> (base op code, modes allowed, immediate is 16 bits)
MEMORY = {}
for name, k in {'SUB': 0, 'CMP': 1, 'SBC': 2, 'AND': 3 + 1, 'BIT': 5, 'LDA': 6, 'STA': 7,
                'EOR': 8, 'ADC': 9, 'ORA': 0xA, 'ADD': 0xB}.items():
    modes = 'dxe' if name == 'STA' else 'idxe'
    MEMORY[name + 'A'] = (0x80 + k, modes, False)
    MEMORY[name + 'B'] = (0xC0 + k, modes, False)
MEMORY.update({
    'SUBD': (0x83, 'idxe', True), 'ADDD': (0xC3, 'idxe', True), 'CPX': (0x8C, 'idxe', True),
    'LDD': (0xCC, 'idxe', True), 'LDS': (0x8E, 'idxe', True), 'LDX': (0xCE, 'idxe', True),
    'STD': (0xCD, 'dxe', True), 'STS': (0x8F, 'dxe', True), 'STX': (0xCF, 'dxe', True),
    'JSR': (0x8D, 'dxe', True),
})
for name, k in UNARY.items():
    MEMORY[name] = (0x40 + k, 'xe', False)      # index $6x, extended $7x
MEMORY['JMP'] = (0x4E, 'xe', False)


class AsmError(Exception):
    pass


def number(tok):
    if tok.startswith('$'):
        return int(tok[1:], 16)
    if tok.startswith('%'):
        return int(tok[1:], 2)
    return int(tok, 10)


def evaluate(expr, symbols, here, strict):
    expr = expr.strip()
    out = []
    i = 0
    unknown = False
    while i < len(expr):
        c = expr[i]
        if c == "'" and i + 2 < len(expr) and expr[i + 2] == "'":
            out.append(str(ord(expr[i + 1])))
            i += 3
            continue
        m = re.match(r'\$[0-9A-Fa-f]+|%[01]+|[0-9]+', expr[i:])
        if m:
            out.append(str(number(m.group(0))))
            i += len(m.group(0))
            continue
        m = re.match(r'[A-Za-z_.][A-Za-z0-9_.]*', expr[i:])
        if m:
            name = m.group(0).upper()
            if name in symbols:
                out.append(str(symbols[name]))
            elif strict:
                raise AsmError('undefined symbol %s' % m.group(0))
            else:
                unknown = True
                out.append('0')
            i += len(m.group(0))
            continue
        if c == '*':
            prev = ''.join(out).rstrip()
            if not prev or prev[-1] in '(+-*/%&|^<>~,':
                out.append(str(here))
                i += 1
                continue
        out.append(c)
        i += 1
    try:
        value = eval(''.join(out), {'__builtins__': {}}, {})
    except Exception as e:
        raise AsmError('bad expression %r: %s' % (expr, e))
    return int(value), unknown


def split_operands(text):
    parts, depth, cur, quote = [], 0, '', False
    for c in text:
        if c == '"':
            quote = not quote
        if c == ',' and depth == 0 and not quote:
            parts.append(cur.strip())
            cur = ''
            continue
        if c == '(':
            depth += 1
        if c == ')':
            depth -= 1
        cur += c
    if cur.strip():
        parts.append(cur.strip())
    return parts


def parse_line(raw):
    line = raw.rstrip('\n')
    if line.lstrip().startswith('*') and not line.strip().startswith('*='):
        return None, None, ''
    # strip a comment outside quotes
    out, quote = '', False
    for c in line:
        if c == '"':
            quote = not quote
        if c == ';' and not quote:
            break
        out += c
    line = out.rstrip()
    if not line.strip():
        return None, None, ''
    label = None
    if not line[0].isspace():
        m = re.match(r'([A-Za-z_.][A-Za-z0-9_.]*):?\s*(.*)', line)
        label, line = m.group(1).upper(), m.group(2)
    else:
        line = line.strip()
    m = re.match(r'(\S+)\s*(.*)', line)
    if not m:
        return label, None, ''
    return label, m.group(1).upper(), m.group(2).strip()


def assemble(lines):
    symbols = {}
    sizes = {}
    for _ in range(12):
        image, listing, changed = assemble_pass(lines, symbols, sizes, strict=False)
        if not changed:
            break
    image, listing, _ = assemble_pass(lines, symbols, sizes, strict=True)
    return image, listing, symbols


def assemble_pass(lines, symbols, sizes, strict):
    pc = 0xF000
    image = {}
    listing = []
    changed = False
    checksum_at = None
    for n, raw in enumerate(lines, 1):
        try:
            label, op, arg = parse_line(raw)
            if op == 'EQU' or op == '=':
                value, _ = evaluate(arg, symbols, pc, strict)
                if symbols.get(label) != value:
                    changed = True
                symbols[label] = value
                continue
            if label:
                if symbols.get(label) != pc:
                    changed = True
                symbols[label] = pc
            if not op:
                continue
            here = pc
            data = encode(op, arg, symbols, pc, sizes, n, strict)
            if op == 'ORG':
                pc, _ = evaluate(arg, symbols, pc, strict)
                continue
            if op == 'RMB':
                cnt, _ = evaluate(arg, symbols, pc, strict)
                pc += cnt
                continue
            if op == 'CHECKSUM':
                checksum_at = pc
                data = [0]
            for i, b in enumerate(data):
                image[pc + i] = b & 0xFF
            listing.append('%04X  %-12s %s' % (here, ' '.join('%02X' % b for b in data[:4]), raw.rstrip()))
            pc += len(data)
        except AsmError as e:
            raise AsmError('line %d: %s\n  %s' % (n, e, raw.rstrip()))
    if checksum_at is not None:
        total = sum(image.get(a, 0xFF) for a in range(0xF000, 0x10000)) & 0xFF
        image[checksum_at] = (-total) & 0xFF
    return image, listing, changed


def encode(op, arg, symbols, pc, sizes, n, strict):
    ev = lambda e: evaluate(e, symbols, pc, strict)
    if op in ('ORG', 'RMB', 'CHECKSUM', 'END'):
        return []
    if op == 'FCB':
        return [ev(e)[0] & 0xFF for e in split_operands(arg)]
    if op == 'FDB':
        out = []
        for e in split_operands(arg):
            v = ev(e)[0]
            out += [(v >> 8) & 0xFF, v & 0xFF]
        return out
    if op == 'FCC':
        m = re.match(r'"(.*)"$', arg)
        if not m:
            raise AsmError('FCC needs "text"')
        return [ord(c) for c in m.group(1)]
    if op in INHERENT:
        if arg:
            raise AsmError('%s takes no operand' % op)
        return [INHERENT[op]]
    if op in BRANCH:
        target, unknown = ev(arg)
        off = target - (pc + 2)
        if not unknown and not -128 <= off <= 127:
            raise AsmError('branch out of range (%d)' % off)
        return [BRANCH[op], off & 0xFF]
    if op in BITOPS:
        parts = split_operands(arg)
        if len(parts) < 2 or not parts[0].startswith('#'):
            raise AsmError('%s #imm,addr or #imm,off,X' % op)
        imm = ev(parts[0][1:])[0]
        if len(parts) == 3 and parts[2].upper() == 'X':
            return [BITOPS[op], imm & 0xFF, ev(parts[1])[0] & 0xFF]
        addr = ev(parts[1].lstrip('<'))[0]
        if not strict and addr > 0xFF:
            addr &= 0xFF
        if strict and addr > 0xFF:
            raise AsmError('%s takes a direct address' % op)
        return [BITOPS[op] + 0x10, imm & 0xFF, addr]
    if op in MEMORY:
        base, modes, wide = MEMORY[op]
        parts = split_operands(arg)
        if len(parts) == 2 and parts[1].upper() == 'X':
            if 'x' not in modes:
                raise AsmError('%s has no indexed mode' % op)
            off = ev(parts[0])[0] if parts[0] else 0
            return [base + 0x20, off & 0xFF]
        if len(parts) != 1:
            raise AsmError('bad operand %r' % arg)
        a = parts[0]
        if a.startswith('#'):
            if 'i' not in modes:
                raise AsmError('%s has no immediate mode' % op)
            v = ev(a[1:])[0]
            return [base, (v >> 8) & 0xFF, v & 0xFF] if wide else [base, v & 0xFF]
        force = None
        if a[0] in '<>':
            force, a = a[0], a[1:]
        v, unknown = ev(a)
        use_dir = 'd' in modes and force != '>' and (force == '<' or (not unknown and 0 <= v <= 0xFF))
        if not strict:
            if sizes.get(n) is not None and sizes[n] != use_dir:
                pass
            sizes[n] = use_dir
        else:
            use_dir = sizes.get(n, use_dir)
        if use_dir:
            return [base + 0x10, v & 0xFF]
        return [base + 0x30, (v >> 8) & 0xFF, v & 0xFF]
    raise AsmError('unknown instruction %s' % op)


def main(argv):
    src, out, lst = None, None, None
    i = 1
    while i < len(argv):
        if argv[i] == '-o':
            out = argv[i + 1]; i += 2
        elif argv[i] == '-l':
            lst = argv[i + 1]; i += 2
        else:
            src = argv[i]; i += 1
    if not src or not out:
        print(__doc__, file=sys.stderr)
        return 2
    with open(src) as f:
        lines = f.readlines()
    try:
        image, listing, _ = assemble(lines)
    except AsmError as e:
        print('%s: %s' % (src, e), file=sys.stderr)
        return 1
    rom = bytearray(0xFF for _ in range(4096))
    for a, b in image.items():
        if not 0xF000 <= a <= 0xFFFF:
            print('%s: byte outside the ROM at $%04X' % (src, a), file=sys.stderr)
            return 1
        rom[a - 0xF000] = b
    with open(out, 'wb') as f:
        f.write(rom)
    if lst:
        with open(lst, 'w') as f:
            f.write('\n'.join(listing) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
