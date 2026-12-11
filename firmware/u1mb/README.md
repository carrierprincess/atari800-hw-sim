# Ultimate1MB startup firmware

`bios.s` is our own firmware for the BIOS slot ($50000-$53FFF) of the Ultimate1MB's flash, for
the `u1mb` block (`src/blocks/u1mb/`). At power-up and after every reset it:

1. turns the internal cartridge (SDX) off and lets the external cartridge through (`$D5E0 = $80`);
2. turns flash writes off, keeps $D210-$D2FF for POKEY, turns VBXE decode off (`$D381 = $E0`);
3. picks BASIC slot 0 and game slot 0, PBI emulation off (`$D382 = $00`);
4. from a copy in RAM at $0480: sets 1088K, OS slot 0, the SDX module off, locks the
   configuration (`$D380 = $93`) and jumps through the OS's reset vector.

The OS in slot 0 is the one the stock 130XE board uses (AltirraOS XL). The OS tells cold from warm
starts itself.

## What the board's own BIOS does that this one does not

A setup menu; settings kept in the DS1305 clock's battery-backed RAM; choosing among the four OS,
BASIC and game slots; SpartaDOS X and its cartridge banks; PBI device emulation and the SIDE/IDE
drivers; the PBI button; setting the clock; the stereo POKEY, Covox and VBXE decode bits;
reflashing slots; a memory test; boot device choices; use of the cold-start flag (COLDF, $D383).

## The flash image

```sh
firmware/u1mb/build.sh OUTDIR /path/to/ATARIBAS.ROM    # OUTDIR outside the repository
```

assembles the BIOS with ca65/ld65 and composes `OUTDIR/u1mb.rom` (512K) with `mkflash`:

| Flash | Contents |
| --- | --- |
| $50000 | this BIOS |
| $60000 | BASIC slot 0: Atari BASIC rev C, from the owner's image file |
| $62000 | BASIC slot 1: Altirra BASIC |
| $70000 | OS slot 0: AltirraOS XL |

ROM contents never go into the repository. The image is burned onto the board's SST39SF040 with
the bench's EPROM programmer; until that path exists, tests load it through the block's `flash`
parameter.

## Inferred, not documented

The Altirra Hardware Reference Manual says that on a U1MB machine the PIA answers only
$D300-$D37F and that $D380-$D3FF reads as an undriven bus where no U1MB register answers. It does
not say how the board keeps the PIA off. The only select of the PIA's decoder that the MMU socket
carries is E1 (the 74LS138's enable), so the block holds E1 high for $D380-$D3FF. The board's
schematic is not public; this is an inference.
