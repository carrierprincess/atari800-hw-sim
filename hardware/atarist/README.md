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
