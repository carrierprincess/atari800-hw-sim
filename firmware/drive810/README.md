# Atari 810 drive firmware

`drive810.asm` is a replacement for the 2K ROM on the Atari 810 side board. It runs on the
simulator's chip-level drive (`src/drive810.c`): a 6507 at 500 kHz with a 6532, a 6810 and an
FD1771, over a modelled disk spinning at 288 RPM under a four-phase stepper.

It was written from the board's wiring, not from the original ROM's code. The memory map, port
assignments and strapping are in the comments at the top of the source.

## Building

```sh
python3 tools/gen_drive810_fw.py            # assemble and write roms/drive810_fw.c
python3 tools/gen_drive810_fw.py --check    # fail if roms/drive810_fw.c is stale
python3 tools/asm6502.py firmware/drive810/drive810.asm build/drive810.bin \
        --origin 0x0800 --size 0x800 --listing build/drive810.lst   # binary and listing
```

The generated `roms/drive810_fw.c` is committed so that builds do not need Python.

## What it does

- Answers its drive number from the two rear switches (D1 to D4).
- Status (`S`), read (`R`), write with verify (`W`), write (`P`) and format (`!`).
- Sectors 1 to 720 on 40 tracks of 18 sectors; anything else, and any other command, is refused.
- Spins the motor up on demand and stops it after three idle seconds.
- Formats tracks in the same physical layout as the original drive: the same sector order
  (each sector 7 after the last), gap bytes and index mark, then reads every sector back and
  returns the list of bad sectors.

## How it was checked

A test harness played the computer's side of the serial bus at the bit level against the drive
models, once with this firmware and once with an original 810 ROM:

| Check | This firmware | Original |
| --- | --- | --- |
| Status after power-up | `00 00 E0 00` | `00 00 E0 00` |
| All 720 sectors of a random disk, scattered order | 720 good, 260.6 s simulated | 720 good, 262.1 s |
| Write with verify, read back, media decoded | match | match |
| Write to a protected disk, then status | `A A E`, `14 BF E0 00` | `A A E`, `14 BF E0 00` |
| Sectors 0 and 721, unknown command | `N` | `N` |
| Format, then read back | 720 clean, 19.5 s | 720 clean, 33.8 s |
| Format reply | `FF FF` then zeros | `FF FF` then zeros |
| Drive number by switch setting | D1, D2, D4, D3 | D1, D2, D4, D3 |

## Where it differs

- **Serial timing window.** It accepts bits of 92 to 97 computer cycles (nominal 94, about 95
  on a PAL machine). The original accepts 90 to 98.
- **Abandoned frames.** If the computer stops partway through a frame, this firmware is ready
  for the next command. The original stops answering.
- **Format time.** It verifies each track in one revolution, so a format takes about 20 s
  instead of 34 s.
