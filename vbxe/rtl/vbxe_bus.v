// vbxe_bus.v - the Atari bus side of the core.
//
// Everything here runs on clk14, which also clocks the computer, so the bus is synchronous: one
// machine cycle is eight clk14. Each bus input is registered once; p2 is PHI2 as seen through that
// register, and ph counts clk14 from the edge where p2 rose (0..3 PHI2 high, 4..7 PHI1).
//
// What the bus does:
//   - Core registers: CSDx low and A7..A5 = 010 ($Dx40-$Dx5F). Reads drive the data bus during
//     PHI2, writes are taken from the last sample before PHI2 falls.
//   - GTIA snoop: writes to $D000-$D0FF are passed on (the core rebuilds GTIA's picture). A write to
//     $D080-$D0FF is the FX core's soft reset, and so is the computer's /RST line.
//   - MEMAC A and B: a CPU or ANTIC access inside an enabled window goes to the VRAM instead of the
//     computer's RAM. /EXTSEL is pulled low for it from late PHI1, before FREDDIE drops /CAS, and
//     the window is only taken while /CASINH is high (RAM selected: never over ROM or I/O).
//   - CPU or ANTIC: ANTIC pulls /HALT low during PHI2 of the cycle before each cycle it takes, so
//     /HALT sampled at the end of PHI2 says who owns the next cycle.
//   - The MEMAC window is checked for the cycle's owner: CPU accesses need MCE/MBCE, ANTIC's MAE/MBAE.
//   - MEMAC uses the VRAM only during ph 7 (reads are requested in ph 6, writes are held one clock
//     so that they are requested in ph 6 as well), which leaves the other slots to the video.
//   - At the end of each cycle (the clock after PHI2 falls) cyc_end pulses with the cycle's owner and
//     the data bus as it was at the end of PHI2: the GTIA rebuild takes P/M DMA data from it.
`default_nettype none

module vbxe_bus (
    input  wire        clk,
    input  wire [15:0] a,
    input  wire [7:0]  d_in,
    output reg  [7:0]  d_out,
    output wire        d_oe,
    input  wire        rw,
    input  wire        phi2,
    input  wire        halt_n,
    input  wire        ref_n,
    input  wire        rst_n,
    input  wire        csd_n,
    input  wire        casinh_n,
    output reg         extsel,
    output wire        soft_reset,
    output wire        cycle_start,
    output reg         antic_cycle,
    output wire [2:0]  phase,       // ph: 0-3 PHI2 high, 4-7 PHI1
    output reg         cyc_end,
    output reg         cyc_antic,
    output reg  [7:0]  cyc_data,
    // core registers
    output reg         reg_we,
    output reg  [4:0]  reg_addr,
    output reg  [7:0]  reg_wdata,
    output wire [4:0]  reg_raddr,
    input  wire [7:0]  reg_rdata,
    // GTIA register writes
    output reg         gtia_we,
    output reg  [4:0]  gtia_addr,
    output reg  [7:0]  gtia_wdata,
    // MEMAC
    input  wire [7:0]  memc,
    input  wire [7:0]  mems,
    input  wire [7:0]  memb,
    output reg         mem_req,
    output reg         mem_we,
    output reg  [18:0] mem_addr,
    output reg  [7:0]  mem_wdata,
    input  wire [7:0]  mem_rdata,
    input  wire        mem_ack
);
    // one register stage on every bus input
    reg [15:0] a_r;
    reg [7:0]  d_r;
    reg        rw_r, p2, p2q, halt_r, ref_r, rst_r, csd_r, cas_r;
    always @(posedge clk) begin
        a_r <= a; d_r <= d_in; rw_r <= rw; p2 <= phi2; p2q <= p2;
        halt_r <= halt_n; ref_r <= ref_n; rst_r <= rst_n; csd_r <= csd_n; cas_r <= casinh_n;
    end

    wire rise = p2 & ~p2q;
    wire fall = ~p2 & p2q;
    assign cycle_start = rise;

    reg [2:0] ph = 3'd7;
    always @(posedge clk)
        if (rise) ph <= 3'd0;
        else if (ph != 3'd7) ph <= ph + 3'd1;
    assign phase = ph;

    // who owns the next cycle: /HALT as it was at the end of PHI2
    reg halt_last = 1'b1;
    reg antic_next = 1'b0;
    always @(posedge clk) begin
        if (p2) halt_last <= halt_r;
        if (fall) antic_next <= ~halt_last;
    end

    // MEMAC window decode for an address and requester
    function [19:0] memac;      // {hit, vram address[18:0]}
        input [15:0] adr;
        input        antic;
        reg   [3:0]  base, page_off;
        reg   [1:0]  sz;
        reg          on_a, in_a, on_b;
        reg   [15:0] off;
        begin
            base = memc[7:4];
            sz   = memc[1:0];
            on_a = mems[7] & (antic ? memc[2] : memc[3]);
            page_off = adr[15:12] - base;
            in_a = (adr[15:12] >= base) && ((sz == 2'd0) ? (page_off == 4'd0) :
                                            (sz == 2'd1) ? (page_off < 4'd2) :
                                            (sz == 2'd2) ? (page_off < 4'd4) : (page_off < 4'd8));
            on_b = (adr[15:14] == 2'b01) & (antic ? memb[6] : memb[7]);
            off  = {page_off, adr[11:0]};
            if (on_a && in_a)
                case (sz)
                    2'd0: memac = {1'b1, mems[6:0], off[11:0]};
                    2'd1: memac = {1'b1, mems[6:1], off[12:0]};
                    2'd2: memac = {1'b1, mems[6:2], off[13:0]};
                    default: memac = {1'b1, mems[6:3], off[14:0]};
                endcase
            else if (on_b)
                memac = {1'b1, memb[4:0], adr[13:0]};
            else
                memac = 20'd0;
        end
    endfunction

    // Timing, counted in ph (PHI2 is physically high from just after ph 6 to just after ph 2,
    // because every input passes one register): the address is settled by ph 5, three clk14 after
    // PHI1 began. The cycle is decoded then; a VRAM read starts at once and is on the data bus two
    // clk14 before PHI2 falls. Read data is driven until one clk14 after the fall.
    wire [19:0] win_now = memac(a_r, antic_next);   // antic_next turns over at the fall
    wire        hit_now = win_now[19] & cas_r & ref_r;
    wire        decode  = (ph == 3'd5);

    // /EXTSEL while the address is in a window, from settled to just after PHI2 falls
    always @(posedge clk)
        extsel <= hit_now & (ph >= 3'd4 || ph <= 3'd2);

    reg        sel_reg, sel_mem, sel_gtia, rd_cycle;
    reg [15:0] a_cyc;
    reg [18:0] vaddr;
    reg [7:0]  d_hold;
    reg        mem_wr_pend = 1'b0;
    initial begin cyc_end = 1'b0; cyc_antic = 1'b0; cyc_data = 8'hFF; antic_cycle = 1'b0; end
    always @(posedge clk) begin
        reg_we <= 1'b0; gtia_we <= 1'b0; mem_req <= 1'b0; cyc_end <= 1'b0;
        if (fall) begin
            cyc_end   <= 1'b1;
            cyc_antic <= antic_cycle;
            cyc_data  <= d_hold;
        end
        if (mem_wr_pend) begin
            mem_wr_pend <= 1'b0;
            mem_req     <= 1'b1;
            mem_we      <= 1'b1;
        end
        if (decode) begin
            antic_cycle <= antic_next;
            a_cyc    <= a_r;
            rd_cycle <= rw_r;
            sel_reg  <= ~csd_r && a_r[7:5] == 3'b010;
            sel_gtia <= a_r[15:8] == 8'hD0;
            sel_mem  <= hit_now;
            vaddr    <= win_now[18:0];
            if (hit_now && rw_r) begin
                mem_req  <= 1'b1;
                mem_we   <= 1'b0;
                mem_addr <= win_now[18:0];
            end
        end
        if (fall && !rd_cycle) begin             // writes take the last sample before PHI2 fell
            if (sel_reg) begin
                reg_we <= 1'b1; reg_addr <= a_cyc[4:0]; reg_wdata <= d_hold;
            end
            if (sel_gtia) begin
                gtia_we <= 1'b1; gtia_addr <= a_cyc[4:0]; gtia_wdata <= d_hold;
            end
            if (sel_mem) begin
                mem_wr_pend <= 1'b1; mem_addr <= vaddr; mem_wdata <= d_hold;
            end
        end
        if (fall) begin
            sel_reg <= 1'b0; sel_mem <= 1'b0; sel_gtia <= 1'b0;
        end
        if (p2) d_hold <= d_r;
    end
    assign reg_raddr = a_cyc[4:0];

    // read data: VRAM data straight from the SRAM the clock it arrives, then held
    reg [7:0] mem_q;
    always @(posedge clk)
        if (mem_ack && !mem_we) mem_q <= mem_rdata;
    always @(*)
        d_out = sel_mem ? ((mem_ack && !mem_we) ? mem_rdata : mem_q) : reg_rdata;
    assign d_oe = rd_cycle & (sel_reg | sel_mem);

    // soft reset: the /RST line, or a write to the GTIA copy at $D080-$D0FF
    reg soft_wr;
    always @(posedge clk)
        soft_wr <= fall && !rd_cycle && sel_gtia && a_cyc[7];
    assign soft_reset = ~rst_r | soft_wr;

    wire unused = &{1'b0, a_cyc[6:5]};
endmodule

`default_nettype wire
