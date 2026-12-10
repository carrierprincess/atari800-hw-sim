// vbxe_core.v - the VBXE logic shared by every board: bus interface, register file, MEMAC,
// GTIA rebuild, XDL and overlay, blitter, palettes. FX core compatible.
//
// It has no pads. A board's top file (vbxe_top.v for the 2.1, vbxe3_top.v for the VBXE 3) gives it
// a clock with eight cycles per machine cycle and connects the Atari bus, the video memory and the
// video output the way that board is wired.
//
// Video timing. A color clock is four clk: bus phases 0-3 and 4-7 (vbxe_bus). AN0-AN2 are sampled
// in phase AN_PH (and AN_PH + 4), and the GTIA rebuild steps at the end of phases 3 and 7. The
// rebuild's timing (checked against the Altirra Hardware Reference Manual in sim/tb_gtia.cpp)
// assumes that the AN code sampled at the end of phase 3 is for screen position 2c-2, where c is
// the machine cycle whose PHI2 is phases 0-3. That is the relationship to confirm on a real board;
// AN_PH moves the sampling point if ANTIC's AN timing needs it.
`default_nettype none

module vbxe_core #(
    parameter [1:0] AN_PH = 2'd1
) (
    input  wire        clk14,
    // Atari bus
    input  wire [15:0] a,
    input  wire [7:0]  d_in,
    output wire [7:0]  d_out,
    output wire        d_oe,
    input  wire        rw,
    input  wire        phi2,
    input  wire        halt_n,
    input  wire        ref_n,
    input  wire        rst_n,
    input  wire [2:0]  an,
    input  wire        csd_n,      // D6xx (or D7xx) page select from the computer's decoder
    input  wire        casinh_n,   // MMU /CASINH: low while ROM or I/O is selected
    output wire        irq,
    output wire        extsel,
    // video memory, 512K x 8
    output wire [18:0] ra,
    input  wire [7:0]  rd_in,
    output wire [7:0]  rd_out,
    output wire        rd_oe,
    output wire        roe_n,
    output wire        rwe_n,
    output wire        rcs_n,
    // video: one pixel per clk (four per color clock), with the position it belongs to
    output wire [6:0]  red,
    output wire [6:0]  grn,
    output wire [6:0]  blu,
    output wire        blank,
    output wire [7:0]  hpos,
    output wire [8:0]  line,
    output wire        vsync,
    output wire        pal,
    output wire [2:0]  phase
);
    wire        soft_reset;

    // bus -> register file
    wire        reg_we;
    wire [4:0]  reg_addr;
    wire [7:0]  reg_wdata;
    wire [4:0]  reg_raddr;
    wire [7:0]  reg_rdata;
    // bus -> GTIA snoop
    wire        gtia_we;
    wire [4:0]  gtia_addr;
    wire [7:0]  gtia_wdata;
    // MEMAC
    wire [7:0]  memc, mems, memb;
    wire        mem_req, mem_we;
    wire [18:0] mem_addr;
    wire [7:0]  mem_wdata, mem_rdata;
    wire        mem_ack;
    wire        cycle_start;
    wire        antic_cycle;
    wire [2:0]  ph;
    wire        cyc_end, cyc_antic;
    wire [7:0]  cyc_data;

    vbxe_bus u_bus (
        .clk(clk14), .a(a), .d_in(d_in), .d_out(d_out), .d_oe(d_oe), .rw(rw), .phi2(phi2),
        .halt_n(halt_n), .ref_n(ref_n), .rst_n(rst_n), .csd_n(csd_n), .casinh_n(casinh_n),
        .extsel(extsel), .soft_reset(soft_reset), .cycle_start(cycle_start), .antic_cycle(antic_cycle),
        .phase(ph), .cyc_end(cyc_end), .cyc_antic(cyc_antic), .cyc_data(cyc_data),
        .reg_we(reg_we), .reg_addr(reg_addr), .reg_wdata(reg_wdata), .reg_raddr(reg_raddr), .reg_rdata(reg_rdata),
        .gtia_we(gtia_we), .gtia_addr(gtia_addr), .gtia_wdata(gtia_wdata),
        .memc(memc), .mems(mems), .memb(memb),
        .mem_req(mem_req), .mem_we(mem_we), .mem_addr(mem_addr), .mem_wdata(mem_wdata),
        .mem_rdata(mem_rdata), .mem_ack(mem_ack));

    // palette write port from the register file
    wire [2:0]  pal_we;         // R, G, B written separately
    wire [9:0]  pal_waddr;
    wire [6:0]  pal_wdata;
    wire [9:0]  pal_raddr;
    wire [20:0] pal_rdata;

    // video and blitter controls (their consumers are not built yet)
    wire        xdl_enabled, xcolor, no_trans, trans15, blit_start, blit_stop, colclr;
    wire [18:0] xdl_adr, bl_adr;
    wire [7:0]  colmask, prio0, prio1, prio2, prio3, coldetect;
    wire [7:0]  blt_coll;
    wire [1:0]  blt_busy;
    wire        blt_done;

    vbxe_regs u_regs (
        .clk(clk14), .soft_reset(soft_reset), .we(reg_we), .addr(reg_addr), .wdata(reg_wdata),
        .raddr(reg_raddr), .rdata(reg_rdata), .memc(memc), .mems(mems), .memb(memb),
        .pal_we(pal_we), .pal_waddr(pal_waddr), .pal_wdata(pal_wdata), .irq(irq),
        .xdl_enabled(xdl_enabled), .xcolor(xcolor), .no_trans(no_trans), .trans15(trans15),
        .xdl_adr(xdl_adr), .bl_adr(bl_adr), .blit_start(blit_start), .blit_stop(blit_stop),
        .colmask(colmask), .colclr(colclr), .p0(prio0), .p1(prio1), .p2(prio2), .p3(prio3),
        .coldetect(coldetect), .blt_collision(blt_coll), .blt_busy(blt_busy), .blt_done(blt_done));

    vbxe_palette u_pal (
        .clk(clk14), .we(pal_we), .waddr(pal_waddr), .wdata(pal_wdata),
        .raddr(pal_raddr), .rdata(pal_rdata));

    // VRAM: one SRAM, shared by slot.
    wire [7:0] v_rdata;
    wire       v_gnt, v_ack, x_gnt, x_ack, b_gnt, b_ack, v_req, x_req;
    wire [18:0] v_addr, x_addr, b_addr;
    wire        b_req, b_we;
    wire [7:0]  b_wdata;

    vbxe_blit u_blit (
        .clk(clk14), .start(blit_start), .stop(blit_stop), .bl_adr(bl_adr),
        .coll_code(blt_coll), .busy(blt_busy), .done(blt_done),
        .b_req(b_req), .b_we(b_we), .b_addr(b_addr), .b_wdata(b_wdata),
        .b_gnt(b_gnt), .b_ack(b_ack), .rdata(v_rdata));
    vbxe_vram u_vram (
        .clk(clk14),
        .m_req(mem_req), .m_we(mem_we), .m_addr(mem_addr), .m_wdata(mem_wdata),
        .m_rdata(mem_rdata), .m_ack(mem_ack),
        .v_req(v_req), .v_addr(v_addr), .v_gnt(v_gnt), .v_ack(v_ack),
        .x_req(x_req), .x_addr(x_addr), .x_gnt(x_gnt), .x_ack(x_ack),
        .b_req(b_req), .b_we(b_we), .b_addr(b_addr), .b_wdata(b_wdata), .b_gnt(b_gnt), .b_ack(b_ack),
        .rdata(v_rdata),
        .ra(ra), .rd_in(rd_in), .rd_out(rd_out), .rd_oe(rd_oe),
        .roe_n(roe_n), .rwe_n(rwe_n), .rcs_n(rcs_n));

    // ---------------------------------------------------------------- GTIA rebuild
    wire       am_on, am_res;
    wire [7:0] am_pf0, am_pf1, am_pf2;
    wire [1:0] am_mask;
    reg  [2:0] an_s = 3'b010;
    always @(posedge clk14)
        if (ph[1:0] == AN_PH) an_s <= an;
    wire       cc_en = (ph[1:0] == 2'd3);
    wire [7:0] g_col_l, g_col_r, g_hpos;
    wire [8:0] g_lay_l, g_lay_r, g_line;
    wire       g_blank, g_vsync, g_pal;
    vbxe_gtia u_gtia (
        .clk(clk14), .cc_en(cc_en), .an(an_s),
        .we(gtia_we), .waddr(gtia_addr), .wdata(gtia_wdata),
        .cyc_end(cyc_end), .cyc_antic(cyc_antic), .cyc_data(cyc_data), .xcolor(xcolor),
        .am_on(am_on), .am_pf0(am_pf0), .am_pf1(am_pf1), .am_pf2(am_pf2), .am_res(am_res), .am_mask(am_mask),
        .col_l(g_col_l), .col_r(g_col_r), .lay_l(g_lay_l), .lay_r(g_lay_r), .blank(g_blank),
        .hpos(g_hpos), .vsync(g_vsync), .line(g_line), .pal(g_pal));

    // ---------------------------------------------------------------- XDL, overlay, final color
    wire [9:0] pix;
    wire       blank_d;
    vbxe_video u_video (
        .clk(clk14), .ph(ph), .cc_en(cc_en),
        .g_hpos(g_hpos), .g_line(g_line), .g_vsync(g_vsync), .g_blank(g_blank),
        .g_col_l(g_col_l), .g_col_r(g_col_r), .g_lay_l(g_lay_l), .g_lay_r(g_lay_r),
        .am_on(am_on), .am_pf0(am_pf0), .am_pf1(am_pf1), .am_pf2(am_pf2), .am_res(am_res), .am_mask(am_mask),
        .xdl_enabled(xdl_enabled), .xdl_adr(xdl_adr), .no_trans(no_trans), .trans15(trans15),
        .colmask(colmask), .colclr(colclr), .prio0(prio0), .prio1(prio1), .prio2(prio2), .prio3(prio3),
        .coldetect(coldetect),
        .v_req(v_req), .v_addr(v_addr), .v_gnt(v_gnt), .v_ack(v_ack),
        .x_req(x_req), .x_addr(x_addr), .x_gnt(x_gnt), .x_ack(x_ack), .rdata(v_rdata),
        .pix(pix), .pix_blank(blank_d));

    // ---------------------------------------------------------------- pixels out
    // The palette read is registered, then the DACs are; black in blank.
    assign pal_raddr = pix;
    reg       blank_q = 1'b1;
    reg [6:0] r_q = 7'd0, g_q = 7'd0, b_q = 7'd0;
    always @(posedge clk14) begin
        blank_q <= blank_d;
        r_q <= blank_d ? 7'd0 : pal_rdata[20:14];
        g_q <= blank_d ? 7'd0 : pal_rdata[13:7];
        b_q <= blank_d ? 7'd0 : pal_rdata[6:0];
    end
    assign red   = r_q;
    assign grn   = g_q;
    assign blu   = b_q;
    assign blank = blank_q;
    assign hpos  = g_hpos;
    assign line  = g_line;
    assign vsync = g_vsync;
    assign pal   = g_pal;
    assign phase = ph;

    wire unused = &{1'b0, antic_cycle, cycle_start};
endmodule

`default_nettype wire
