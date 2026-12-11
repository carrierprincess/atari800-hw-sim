# Atari 520ST main board (C070231)

`atarist.kicad_pcb` is sporniket's KiCad conversion of the Atari 260ST/520ST motherboard C070231,
copied unchanged from
https://github.com/sporniket/kicad-conversions--atari-260-520-st-motherboard--c070231
(commit 4986f90e1c24de7f873afeef846330134cde7df7, 2024-06-08). It is marked CC0 1.0 Universal;
the licence text is in `LICENSE`.

The schematic follows Atari's sheets. The author describes the copper as an approximate
reconstruction from degraded service-manual scans and the project as a work in progress, so the
nets are what fujibench uses and the track layout is only a picture.

`tools/gen_atarist_board.py` generates `src/blocks/atarist/board_data.c` from this file. The file
is KiCad 7; the generator reads its `fp_text` references and values as properties and leaves the
rest to `tools/gen_board_from_kicad.py`.

## Corrections to the conversion

- The Shifter's clock: Atari's 520ST and 1040ST schematics (sheet 2) put the 32 MHz clock on
  U31 pin 2 (XTL1) and R127 (10K to ground) on pin 1 (XTL0). The conversion had the two pads'
  nets the other way round; they are swapped back on U31's pads. The tracks to those pads were
  not redrawn.
- The keyboard and MIDI ACIAs' interrupt: Atari's 520ST schematic (C070231 sheet 1) has R3,
  1K from +5 V to the MFP's I4 (pin 26), the open-drain /IRQ line of both 6850s. The conversion
  had no R3, which left the line floating. R3 is added near R4, on a spot where its pads clear
  the copper; it is not routed.
