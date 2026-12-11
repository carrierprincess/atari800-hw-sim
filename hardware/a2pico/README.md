# A2Pico v2.6

From the A2Pico project (rallepalaveev/a2pico, v2.6). The board design is by Ralle Palaveev,
the A2Pico concept by Oliver Schmidt; MIT License, notice in `LICENSE-a2pico.md`.

`a2pico.kicad_pcb` is the project's `A2Pico.v2.6/A2Pico.kicad_pcb` (repository commit 28c7d9c)
converted by `tools/a2pico_board.py`:

- the 50 single-pad slot fingers become one edge connector, J4 (`Apple2_slot`), pad numbers as
  on the Apple II slot; the 10 micro SD pads become J3
- copper with no net in the source is named from what it joins: `Net-(J4-Pad23)` (INT IN to
  INT OUT), `Net-(J4-Pad24)` (DMA IN to DMA OUT), `Net-(LED1-Pad2)`, `Net-(R1-Pad1)`
- a title block with the credit, and the front silkscreen name stamped by
  `tools/stamp_fujibench.py`

Copper, pads, holes and part positions are the source board's. Regenerate with

    python3 -I tools/a2pico_board.py
    python3 -I tools/gen_board_from_kicad.py hardware/a2pico/a2pico.kicad_pcb bd_a2pico \
        --title "A2PICO V2.6" --ref-prefix A2P_ --net-prefix 'A2P$' > src/blocks/a2pico/board_data.c

On the bench the card is the `a2pico` block (`src/blocks/a2pico/`): U1 a Raspberry Pi Pico
(`src/blocks/rp2040/`) running softSP (`src/blocks/rp2040/softsp/`), U2-U4 74LVC245, U5 74F11.
Its flash is a chip record made from softSP's ROM image by `tools/softsp_firmware_data.sh`; the
image is not in the repository. The board is single sided, so in the board view the slot's
back fingers (26-50) are drawn over the front ones.
