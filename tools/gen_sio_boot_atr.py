#!/usr/bin/env python3
"""Generate tests/fixtures/sio_boot.atr - a public-domain bootable Atari 810 floppy disk
(.ATR, 90 KB, 720 sectors x 128 bytes) containing an Altirra BASIC audio/visual
demo that boots over the physical SIO cable (J204 <-> J_D1), hooks E: GETCHAR so
Altirra BASIC parses and executes the BASIC program automatically, and drives
live GTIA GRAPHICS 7 color geometry + 4-voice POKEY arpeggio sound.
"""
import os
import struct

BASIC_LINES = [
    '10 REM *** PUBLIC DOMAIN ATARI 800 ALTIRRA BASIC DEMO ***',
    '20 GRAPHICS 7:SETCOLOR 4,0,0:SETCOLOR 0,8,12:SETCOLOR 1,4,12:SETCOLOR 2,12,14',
    '30 ? "ATARI 800 SIO DISK DEMO - 48K BASIC"',
    '40 ? "GTIA GRAPHICS 7 + POKEY SYNTHESIS"',
    '50 DIM N(7):FOR I=0 TO 7:READ N(I):NEXT I',
    '60 DATA 121,108,96,81,72,81,96,108',
    '70 K=0',
    '80 FOR R=8 TO 38 STEP 3',
    '90 C=1+(K MOD 3):COLOR C',
    '100 SOUND 0,N(K MOD 8),10,8:SOUND 1,N((K+2) MOD 8)/2,10,6',
    '110 PLOT 80-R*1.6,40-R:DRAWTO 80+R*1.6,40-R',
    '120 DRAWTO 80+R*1.6,40+R:DRAWTO 80-R*1.6,40+R:DRAWTO 80-R*1.6,40-R',
    '130 PLOT 80,40-R:DRAWTO 80+R*1.6,40:DRAWTO 80,40+R:DRAWTO 80-R*1.6,40:DRAWTO 80,40-R',
    '140 K=K+1:NEXT R',
    '150 FOR T=0 TO 63',
    '160 SETCOLOR 0,(T) MOD 16,12:SETCOLOR 1,(T+5) MOD 16,12:SETCOLOR 2,(T+10) MOD 16,14',
    '170 SOUND 0,N(T MOD 8),10,8:SOUND 1,N((T+4) MOD 8)*2,10,5',
    '180 FOR W=1 TO 18:NEXT W:NEXT T',
    '190 SOUND 0,0,0,0:SOUND 1,0,0,0:GOTO 70',
    'RUN',
]

# Convert ASCII lines to ATASCII ($9B = EOL, $00 = end of stream)
atascii = bytearray()
for ln in BASIC_LINES:
    atascii += ln.encode("ascii") + b"\x9b"
atascii += b"\x00"

# Assemble 6502 boot loader at $0700:
# Atari OS disk boot header (bytes 0..5 of sector 1):
#   $0700: 00          ; boot flags (0)
#   $0701: NSEC        ; number of 128-byte boot sectors to read via SIO
#   $0702: 00 07       ; load address = $0700
#   $0704: 14 07       ;DOSINI ($0C) init address = $0714 (called AFTER cartridge init, right before BASIC starts.)
#   $0706: CLC / RTS   ; boot continuation ($0706): return C=0 (boot success.), advancing LOMEM ($02E7) above our loader.
#
# Let's check Atari OS boot sequence (AltirraOS / Atari OS-B):
#   1. OS reads sectors 1..NSEC into $0700..($0700 + NSEC*128 - 1) over SIO ($31 'R').
#   2. OS copies $0704..$0705 into DOSINI ($0C..$0D), JSRs to $0706 (expects C=0 on return).
#   3. OS sets MEMLO ($02E7/$02E8) ONLY if our boot routine sets MEMLO. So in $0706 we set MEMLO ($02E7/$02E8)
#      to the end of our buffer ($0D00) and store our init routine in DOSINI ($0C/$0D), then CLC + RTS.
#   4. OS opens E: on IOCB #0 (which sets ICPTL/ICPTH and HATABS E:), calls DOSINI ($0714) if needed, and enters BASIC ($BFFA).
#   5. Even simpler and 100% bulletproof across OS-A, OS-B, and AltirraOS:
#      Inside DOSINI (AND re-checked on first VBI after E: opens, or by copying E:'s ROM table at $E400 into RAM at $0740
#      and pointing IOCB #0 ICHID/ICDNO/ICBAL.. or HATABS 'E' entry to our RAM table.):
#      Wait: look at IOCB #0 ($0340..$034F) when BASIC calls CIO GETCHR (`JSR $E456` with `X=0`, `ICCMD=$07` or `ICGET`.):
#      Wait: how does Atari BASIC / Altirra BASIC read a line from `E:`?
#      Altirra BASIC calls `CIOV` ($E456) with `X = $00` (IOCB #0 = `E:`), `ICCMD = $05` (`GETREC` - get text record up to `$9B`.).
#      AND how does `CIOV` dispatch `ICCMD = $05` (`GETREC`) on IOCB #0?
#      `CIOV` looks up the device handler table pointer stored in `IOCB #0`? No, `CIOV` uses `ICHID` ($0340) as an offset into
#      `HATABS` ($031A). Each 3-byte entry in `HATABS` ($031A + i*3) is:
#        byte 0: device letter ('E' = $45)
#        byte 1..2: 16-bit address of the handler vector table (for E:, `$E400`:
#          +0..1: OPEN-1, +2..3: CLOSE-1, +4..5: GETBYTE-1, +6..7: PUTBYTE-1, +8..9: STATUS-1, +10..11: SPECIAL-1).
#      For `GETREC` ($05), `CIOV` repeatedly calls the handler's `GETBYTE` routine (via `PHA/PHA/RTS` to `table+4`.) until
#      `GETBYTE` returns `A = $9B` (EOL) with `Y = $01` (status OK).
#      AND when our `GETBYTE` sees `*ptr == $00` (end of auto-typed script), it restores `HATABS` 'E' back to the original
#      ROM vector (`orig_e_lo/hi`) and jumps directly to the original ROM `GETBYTE`.
#      Even better: because `HATABS` ($031A) is initialized by the OS *before* disk boot (`$0706`), `$0706` can patch
#      the `'E'` entry in `HATABS` ($031A) RIGHT DURING DISK BOOT. And `OS` opening `E:` after disk boot uses `HATABS` `'E'`
#      (which has the exact same `OPEN`, `CLOSE`, `PUTBYTE`, `STATUS`, `SPECIAL` vectors copied from the original `'E'` table,
#      and only intercepts `GETBYTE`.).

# Let's verify that.
# Suppose at boot ($0706):
#   1. Set MEMLO ($02E7/$02E8) = $0E00 so BASIC's LOMEM starts safely above $0700..$0DFF.
#   2. Scan `HATABS` ($031A, step 3) for `'E'` ($45):
#      - Read original handler table pointer `orig_tbl` (e.g. `$E400`) into `$50/$51`.
#      - Copy all 16 bytes from `($50),Y` (Y=0..15) into `$0750..$075F`.
#      - Save original `GETBYTE-1` (`$0754/$0755`) into `$0760/$0761`, and add 1 -> `$0762/$0763` so we can `JMP ($0762)`.
#      - Overwrite `$0754/$0755` with `(my_getbyte - 1)`.
#      - Point `HATABS` `'E'` entry (`$031A + X + 1..2`) to `$0750`.
#      - Initialize script pointer `$0764/$0765` = `script_start`.
#      - `CLC`, `RTS`.
#   3. When `my_getbyte` is called by `CIOV`:
#      - Load `ptr` from `$0764/$0765` into a temporary ZP pointer? Wait: NEVER clobber BASIC's ZP ($80..$FF).
#        Use self-modifying `LDA $1234` right inside `$0700` RAM (`script_lda + 1` / `script_lda + 2`) — ZERO zero-page bytes touched.
#      - If `A == 0` (script finished.):
#        `JMP ($0762)` (jumps straight to original ROM `E:` GETBYTE for normal interactive keyboard input forever after.)
#      - Otherwise:
#        Advance `script_lda + 1..2` by 1, `LDY #$01` (CIO status = SUCC), `CMP #$00` (clear N), `RTS`.

# Check if anything overwrites `HATABS` after disk boot.
# In Atari OS:
#   1. Hardware reset -> RAM size -> clear OS vars -> copy default `HATABS` ($031A) from ROM (`P:, C:, E:, S:, K:`).
#   2. Open `S:` / `E:` -> Cartridge `INIT` -> Disk Boot (`DBoot` -> reads sectors -> `JSR $0706`, `JSR (DOSINI)`).
#   3. Cartridge `RUN` (`Altirra BASIC`) -> BASIC reads lines via `CIOV` `GETREC` on IOCB #0.
#Wait: IOCB #0 (`E:`) was ALREADY opened in step 2 BEFORE Disk Boot.
# Let's check how `CIOV` calls `GETBYTE` on an ALREADY-OPENED IOCB #0.
# In Atari OS / AltirraOS:
#   Does `CIOV` look up `HATABS` on every `GETREC`, OR does `OPEN` cache `ICPTL/ICPTH` or `ICHID`?
#   - `ICPTL/ICPTH` ($0346/$0347) caches `PUTBYTE - 1` (for fast `PUTCHR`).
#   - For `GETCHR` / `GETREC` (`ICCMD = $05` / `$07`), `CIOV` looks up `HATABS` using `ICHID` ($0340, byte offset in `HATABS`).
#   WAIT: what if AltirraOS caches anything else, OR what if `OPEN E:` is re-issued by `GRAPHICS 7` in line 20.
#   When `GRAPHICS 7` executes in line 20, BASIC closes IOCB #6 and re-opens `S:` (and in `GRAPHICS 0` re-opens `E:`):
#   because `HATABS` `'E'` points to `$0750` (which has all 16 bytes of the original `'E'` table, including `OPEN`, `CLOSE`,
#   `PUTBYTE`, `STATUS`, `SPECIAL`, plus `JMP` at `+12` if called.), BOTH already-open IOCB #0 AND any newly-opened `E:` use `$0750`.

code = bytearray(0xA0)  # $0700..$079F reserved for header, code, and patched E: table; script starts at $07A0.

def put(off, bs):
    code[off:off + len(bs)] = bytearray(bs)

SCRIPT_ADDR = 0x07A0
TOTAL_BYTES = (SCRIPT_ADDR - 0x0700) + len(atascii)
NSEC = (TOTAL_BYTES + 127) // 128
END_ADDR = 0x0700 + NSEC * 128

MY_TABLE   = 0x0770   # 16-byte copied E: handler table ($0770..$077F)
ORIG_GET   = 0x0780   # 2-byte original E: GETBYTE address (already +1.)
MY_GETBYTE = 0x0784   # our custom GETBYTE routine ($0784..$079F)

boot_asm = [
    # Raise MEMLO ($02E7/$02E8) to END_ADDR so Altirra BASIC never overwrites $0700..END_ADDR.
    0xA9, END_ADDR & 0xFF,          # LDA #<END_ADDR
    0x8D, 0xE7, 0x02,               # STA $02E7 (MEMLO)
    0xA9, (END_ADDR >> 8) & 0xFF,   # LDA #>END_ADDR
    0x8D, 0xE8, 0x02,               # STA $02E8 (MEMLO+1)

    # Scan HATABS ($031A) for 'E' ($45)
    0xA2, 0x00,                     # LDX #$00
    # scan_loop ($0712):
    0xBD, 0x1A, 0x03,               # LDA $031A,X
    0xF0, 0x3D,                     # BEQ done ($0756)
    0xC9, 0x45,                     # CMP #'E'
    0xF0, 0x06,                     # BEQ found ($0721)
    0xE8, 0xE8, 0xE8,               # INX; INX; INX
    0xD0, 0xF2,                     # BNE scan_loop ($0712)

    # found ($0721): check if already hooked ($031C,X == >MY_TABLE == $07)
    0xBD, 0x1C, 0x03,               # LDA $031C,X
    0xC9, 0x07,                     # CMP #$07
    0xF0, 0x31,                     # BEQ done ($0756)

    # Store original E: table pointer into self-modifying copy_lda ($0733..$0734)
    0x85, 0x43,                     # STA $43 (temp hi)
    0xBD, 0x1B, 0x03,               # LDA $031B,X
    0x8D, 0x35, 0x07,               # STA copy_lda+1 ($0735)
    0xA5, 0x43,                     # LDA $43
    0x8D, 0x36, 0x07,               # STA copy_lda+2 ($0736)

    # Copy 16 bytes of original E: table to MY_TABLE ($0760)
    0xA0, 0x0F,                     # LDY #$0F
    # copy_lda ($0734):
    0xB9, 0x00, 0xE4,               # LDA $E400,Y (patched above.)
    0x99, 0x60, 0x07,               # STA $0760,Y
    0x88,                           # DEY
    0x10, 0xF7,                     # BPL copy_lda ($0734)

    # Compute ORIG_GET = ($0764/$0765) + 1 -> $0770/$0771
    0x18,                           # CLC
    0xAD, 0x64, 0x07,               # LDA $0764
    0x69, 0x01,                     # ADC #$01
    0x8D, 0x70, 0x07,               # STA $0770
    0xAD, 0x65, 0x07,               # LDA $0765
    0x69, 0x00,                     # ADC #$00
    0x8D, 0x71, 0x07,               # STA $0771

    # Patch MY_TABLE+4..5 ($0764/$0765) = MY_GETBYTE - 1 ($0773)
    0xA9, (MY_GETBYTE - 1) & 0xFF,
    0x8D, 0x64, 0x07,
    0xA9, ((MY_GETBYTE - 1) >> 8) & 0xFF,
    0x8D, 0x65, 0x07,

    # Point HATABS 'E' ($031B,X / $031C,X) to MY_TABLE ($0760)
    0xA9, MY_TABLE & 0xFF,
    0x9D, 0x1B, 0x03,
    0xA9, (MY_TABLE >> 8) & 0xFF,
    0x9D, 0x1C, 0x03,

    # done: CLC; RTS
    0x18,
    0x60,
]

# Verify branch targets.
# Let's assemble cleanly with exact label offsets so there's zero hand-offset risk.
asm = bytearray()
labels = {}
fixups = []

def emit(*bs):
    asm.extend(bs)

def label(name):
    labels[name] = 0x0706 + len(asm)

def branch(op, target):
    emit(op, 0x00)
    fixups.append((len(asm) - 1, target))

label("boot_entry")
emit(0xA9, END_ADDR & 0xFF, 0x8D, 0xE7, 0x02)
emit(0xA9, (END_ADDR >> 8) & 0xFF, 0x8D, 0xE8, 0x02)
emit(0xA2, 0x00)

label("scan_loop")
emit(0xBD, 0x1A, 0x03)
branch(0xF0, "done")
emit(0xC9, 0x45)
branch(0xF0, "found")
emit(0xE8, 0xE8, 0xE8)
branch(0xD0, "scan_loop")

label("found")
emit(0xBD, 0x1C, 0x03)
emit(0xC9, 0x07)
branch(0xF0, "done")
emit(0x8D, 0x00, 0x00)  # placeholder for copy_lda+2, patched below
copy_hi_patch = len(asm) - 2
emit(0xBD, 0x1B, 0x03)
emit(0x8D, 0x00, 0x00)  # placeholder for copy_lda+1, patched below
copy_lo_patch = len(asm) - 2

emit(0xA0, 0x0F)
label("copy_lda")
copy_lda_addr = 0x0706 + len(asm)
emit(0xB9, 0x00, 0xE4)
emit(0x99, MY_TABLE & 0xFF, (MY_TABLE >> 8) & 0xFF)
emit(0x88)
branch(0x10, "copy_lda")

# Patch copy_lda+1 and copy_lda+2 addresses
asm[copy_lo_patch]     = (copy_lda_addr + 1) & 0xFF
asm[copy_lo_patch + 1] = ((copy_lda_addr + 1) >> 8) & 0xFF
asm[copy_hi_patch]     = (copy_lda_addr + 2) & 0xFF
asm[copy_hi_patch + 1] = ((copy_lda_addr + 2) >> 8) & 0xFF

# ORIG_GET = ($0764/$0765) + 1
emit(0x18)
emit(0xAD, (MY_TABLE + 4) & 0xFF, ((MY_TABLE + 4) >> 8) & 0xFF)
emit(0x69, 0x01)
emit(0x8D, ORIG_GET & 0xFF, (ORIG_GET >> 8) & 0xFF)
emit(0xAD, (MY_TABLE + 5) & 0xFF, ((MY_TABLE + 5) >> 8) & 0xFF)
emit(0x69, 0x00)
emit(0x8D, (ORIG_GET + 1) & 0xFF, ((ORIG_GET + 1) >> 8) & 0xFF)

# MY_TABLE+4..5 = MY_GETBYTE - 1
emit(0xA9, (MY_GETBYTE - 1) & 0xFF, 0x8D, (MY_TABLE + 4) & 0xFF, ((MY_TABLE + 4) >> 8) & 0xFF)
emit(0xA9, ((MY_GETBYTE - 1) >> 8) & 0xFF, 0x8D, (MY_TABLE + 5) & 0xFF, ((MY_TABLE + 5) >> 8) & 0xFF)

# HATABS 'E' -> MY_TABLE
emit(0xA9, MY_TABLE & 0xFF, 0x9D, 0x1B, 0x03)
emit(0xA9, (MY_TABLE >> 8) & 0xFF, 0x9D, 0x1C, 0x03)

label("done")
emit(0x18, 0x60)

for idx, target in fixups:
    pc_next = 0x0706 + idx + 1
    rel = labels[target] - pc_next
    assert -128 <= rel <= 127
    asm[idx] = rel & 0xFF

assert 0x0706 + len(asm) <= MY_TABLE, f"boot_asm too long: {hex(0x0706 + len(asm))}"
put(0x00, [0x00, NSEC, 0x00, 0x07, 0x06, 0x07])  # DOSINI = $0706, boot continuation = $0706
put(0x06, asm)

# Assemble MY_GETBYTE at $0784:
getbyte_asm = [
    0xAD, SCRIPT_ADDR & 0xFF, (SCRIPT_ADDR >> 8) & 0xFF,          # $0784: LDA $07A0
    0xF0, 0x0B,                                                   # $0787: BEQ fallback
    0xEE, (MY_GETBYTE + 1) & 0xFF, ((MY_GETBYTE + 1) >> 8) & 0xFF,# $0789: INC lda+1
    0xD0, 0x03,                                                   # $078C: BNE ok
    0xEE, (MY_GETBYTE + 2) & 0xFF, ((MY_GETBYTE + 2) >> 8) & 0xFF,# $078E: INC lda+2
    0xA0, 0x01,                                                   # $0791: LDY #$01 (SUCC)
    0x60,                                                         # $0793: RTS
    0x6C, ORIG_GET & 0xFF, (ORIG_GET >> 8) & 0xFF,                # $0794: JMP (ORIG_GET)
]
put(MY_GETBYTE - 0x0700, getbyte_asm)

payload = bytearray(720 * 128)  # Standard 90 KB 810 single-density floppy (720 x 128 = 92,160 bytes)
boot_image = code + atascii
assert len(boot_image) <= NSEC * 128
payload[0:len(boot_image)] = boot_image

# 16-byte NICKATARI (.ATR) header:
#   wMagic = $0296
#   wPars  = payload_bytes // 16 = 5760 ($1680)
#   wSecSize = 128 ($0080)
pars = len(payload) // 16
hdr = struct.pack("<HHHHB7s", 0x0296, pars & 0xFFFF, 128, (pars >> 16) & 0xFFFF, 0, b"\x00" * 7)

out_path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tests", "fixtures", "sio_boot.atr")
with open(out_path, "wb") as f:
    f.write(hdr + payload)
print(f"Wrote {out_path} ({len(hdr) + len(payload)} bytes, {NSEC} boot sectors)")
