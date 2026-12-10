# VBXE core

A Verilog model of the VBXE 2.1 board's FPGA (FX core 1.26 register set), written from the
published documentation.

- `rtl/` - the core. `vbxe_core.v` is the board-independent logic, `vbxe_top.v` has the VBXE 2.1
  FPGA's pins, `pal0_*.hex` is the power-up palette.
- `capi/` - the FPGA as a chip for a simulator: pin levels in, pin levels out, one call per edge
  of its 14 MHz clock (built with Verilator).

In fujibench the VBXE 2.1 board (`hardware/vbxe21/vbxe21.kicad_pcb`, `src/vbxe_board.c`) is on the bench
beside the 130XE. `--xe --vbxe` fits it as the install guide says: J5 into the ANTIC socket, the
crystal out, wires to FREDDIE, the CPU's /IRQ and the D6xx decoder output. The FPGA, the SRAM and
the regulators are parts on the nets, and the monitor shows what the board's RGB output carries.
`--vbxe-shot out.png` writes the whole 912x312 raster after a headless run.

The build picks this up when Verilator is installed (`-DVBXE=OFF` leaves it out).

Not modelled yet: the ATmega48's firmware (the FPGA counts as configured once it has power), and
FREDDIE dividing the 14 MHz itself (it only checks that the clock is there). A fitted board runs
at pin level only, a few frames a second.
