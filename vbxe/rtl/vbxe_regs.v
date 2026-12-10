// vbxe_regs.v - FX core registers at $Dx40-$Dx5F (FX 1.26 programmer's manual, "Core registers").
//
// Reads: $40 CORE_VERSION ($10 = FX), $41 MINOR_REVISION ($26 = FX 1.26 "a", no RAMBO emulation),
// $4A COLDETECT, $50 BLT_COLLISION_CODE, $53 BLITTER_BUSY, $54 IRQ_STATUS, $5E MEMAC_CONTROL,
// $5F MEMAC_BANK_SEL; every other address in the block reads $FF.
// Soft reset (RESET, or a write to $D080-$D0FF) clears the bits the manual marks "-0": all of
// VIDEO_CONTROL, MCE/MAE, MGE, MBCE/MBAE, the blitter run bit and IRQE. The palette is kept.
`default_nettype none

module vbxe_regs (
    input  wire       clk,
    input  wire       soft_reset,
    input  wire       we,
    input  wire [4:0] addr,
    input  wire [7:0] wdata,
    input  wire [4:0] raddr,
    output reg  [7:0] rdata,
    output reg  [7:0] memc,
    output reg  [7:0] mems,
    output reg  [7:0] memb,
    // palette write: one component at a time, as CR/CG/CB are written
    output reg  [2:0] pal_we,
    output wire [9:0] pal_waddr,
    output reg  [6:0] pal_wdata,
    output wire       irq,
    // video and blitter controls (consumers come later)
    output reg        xdl_enabled,
    output reg        xcolor,
    output reg        no_trans,
    output reg        trans15,
    output reg [18:0] xdl_adr,
    output reg [18:0] bl_adr,
    output reg        blit_start,     // one-clock pulse: BLITTER_START written with D0 = 1
    output reg        blit_stop,      // one-clock pulse: BLITTER_START written with D0 = 0
    output reg  [7:0] colmask,
    output reg        colclr,         // one-clock pulse
    output reg  [7:0] p0, p1, p2, p3,
    input  wire [7:0] coldetect,
    input  wire [7:0] blt_collision,
    input  wire [1:0] blt_busy,       // {BUSY, BCB_LOAD}
    input  wire       blt_done        // one-clock pulse when the blitter goes idle
);
    reg [7:0] csel;
    reg [1:0] psel;
    reg       irqe, irqf;

    assign pal_waddr = {psel, csel};
    assign irq = irqe & irqf;

    initial begin
        memc = 8'h00; mems = 8'h00; memb = 8'h00; csel = 8'h00; psel = 2'd0;
        xdl_enabled = 1'b0; xcolor = 1'b0; no_trans = 1'b0; trans15 = 1'b0;
        xdl_adr = 19'd0; bl_adr = 19'd0; colmask = 8'h00;
        p0 = 8'h00; p1 = 8'h00; p2 = 8'h00; p3 = 8'h00; irqe = 1'b0; irqf = 1'b0;
    end

    always @(posedge clk) begin
        pal_we <= 3'b000;
        blit_start <= 1'b0;
        blit_stop <= 1'b0;
        colclr <= 1'b0;
        if (blt_done) irqf <= 1'b1;
        if (we)
            case (addr)
                5'h00: begin
                    xdl_enabled <= wdata[0]; xcolor <= wdata[1];
                    no_trans <= wdata[2]; trans15 <= wdata[3];
                end
                5'h01: xdl_adr[7:0]   <= wdata;
                5'h02: xdl_adr[15:8]  <= wdata;
                5'h03: xdl_adr[18:16] <= wdata[2:0];
                5'h04: csel <= wdata;
                5'h05: psel <= wdata[1:0];
                5'h06: begin pal_we <= 3'b100; pal_wdata <= wdata[7:1]; end
                5'h07: begin pal_we <= 3'b010; pal_wdata <= wdata[7:1]; end
                5'h08: begin pal_we <= 3'b001; pal_wdata <= wdata[7:1]; end
                5'h09: colmask <= wdata;
                5'h0A: colclr <= 1'b1;
                5'h10: bl_adr[7:0]   <= wdata;
                5'h11: bl_adr[15:8]  <= wdata;
                5'h12: bl_adr[18:16] <= wdata[2:0];
                5'h13: if (wdata[0]) blit_start <= 1'b1; else blit_stop <= 1'b1;
                5'h14: begin irqe <= wdata[0]; irqf <= 1'b0; end   // any write acknowledges
                5'h15: p0 <= wdata;
                5'h16: p1 <= wdata;
                5'h17: p2 <= wdata;
                5'h18: p3 <= wdata;
                5'h1D: memb <= wdata;
                5'h1E: memc <= wdata;
                5'h1F: mems <= wdata;
                default: ;
            endcase
        // CSEL steps after the CB write has gone into the palette (its address is used this clock)
        if (pal_we[0]) csel <= csel + 8'd1;
        if (soft_reset) begin
            xdl_enabled <= 1'b0; xcolor <= 1'b0; no_trans <= 1'b0; trans15 <= 1'b0;
            memc[3:2] <= 2'b00; mems[7] <= 1'b0; memb[7:6] <= 2'b00;
            irqe <= 1'b0; irqf <= 1'b0; blit_stop <= 1'b1;
        end
    end

    always @(*)
        case (raddr)
            5'h00: rdata = 8'h10;
            5'h01: rdata = 8'h26;
            5'h0A: rdata = coldetect;
            5'h10: rdata = blt_collision;
            5'h13: rdata = {6'd0, blt_busy};
            5'h14: rdata = {7'd0, irqf};
            5'h1E: rdata = memc;
            5'h1F: rdata = mems;
            default: rdata = 8'hFF;
        endcase
endmodule

`default_nettype wire
