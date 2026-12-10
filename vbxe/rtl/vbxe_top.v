// vbxe_top.v - VideoBoard XE 2.1 FPGA (U2).
//
// The ports are the board's FPGA pins (board/vbxe21_pins.tcl is generated from the board netlist;
// tools/gen_pins.py --check verifies the two agree). The board sits in the ANTIC socket, so the
// FPGA sees the whole Atari bus beside ANTIC: address, data, R/W, PHI0/PHI2, the ANTIC control
// lines and AN0-AN2. It drives /EXTSEL (disables the computer's RAM for MEMAC cycles), /IRQ, the
// 512 KB SRAM and three 7-bit R-2R DACs. clk14 is the master clock, which the board also feeds to
// the computer, so the Atari bus is synchronous to it: eight clk14 per machine cycle.
//
// Everything behind the pins is vbxe_core.
`default_nettype none

module vbxe_top #(
    parameter [1:0] AN_PH = 2'd1
) (
    input  wire        clk14,
    // Atari bus (ANTIC socket)
    input  wire [15:0] a,
    inout  wire [7:0]  d,
    input  wire        rw,
    input  wire        phi0,
    input  wire        phi2,
    input  wire        rdy,
    input  wire        halt_n,
    input  wire        ref_n,
    input  wire        rst_n,
    input  wire [2:0]  an,
    input  wire        csd_n,      // D6xx (or D7xx) page select from the computer's decoder
    input  wire        cfgdis,     // config-latch decode disable (J1.7); not used by the core
    input  wire        casinh_n,   // MMU /CASINH: low while ROM or I/O is selected
    output wire        irq_n,      // open drain
    output wire        extsel_n,   // open drain
    // VRAM
    output wire [18:0] ra,
    inout  wire [7:0]  rd,
    output wire        roe_n,
    output wire        rwe_n,
    output wire        rcs_n,
    // video
    output wire [6:0]  red,
    output wire [6:0]  grn,
    output wire [6:0]  blu,
    output wire        led1,
    // unconnected on the 2.1 board
    output wire        spare27,
    output wire        spare28
);
    wire [7:0] d_out, rd_out, c_hpos;
    wire [8:0] c_line;
    wire [2:0] c_phase;
    wire       c_blank, c_vsync, c_pal;
    wire       d_oe, rd_oe, extsel, irq;

    vbxe_core #(.AN_PH(AN_PH)) u_core (
        .clk14(clk14), .a(a), .d_in(d), .d_out(d_out), .d_oe(d_oe), .rw(rw), .phi2(phi2),
        .halt_n(halt_n), .ref_n(ref_n), .rst_n(rst_n), .an(an), .csd_n(csd_n), .casinh_n(casinh_n),
        .irq(irq), .extsel(extsel),
        .ra(ra), .rd_in(rd), .rd_out(rd_out), .rd_oe(rd_oe), .roe_n(roe_n), .rwe_n(rwe_n), .rcs_n(rcs_n),
        .red(red), .grn(grn), .blu(blu),
        .blank(c_blank), .hpos(c_hpos), .line(c_line), .vsync(c_vsync), .pal(c_pal), .phase(c_phase));

    assign d        = d_oe ? d_out : 8'bz;
    assign rd       = rd_oe ? rd_out : 8'bz;
    assign extsel_n = extsel ? 1'b0 : 1'bz;
    assign irq_n    = irq ? 1'b0 : 1'bz;
    assign led1     = 1'b0;
    assign spare27  = 1'b0;
    assign spare28  = 1'b0;

    // pins the core does not use, and the picture position, which only the DAC-less boards need
    wire unused = &{1'b0, phi0, rdy, cfgdis, c_blank, c_hpos, c_line, c_vsync, c_pal, c_phase};
endmodule

`default_nettype wire
