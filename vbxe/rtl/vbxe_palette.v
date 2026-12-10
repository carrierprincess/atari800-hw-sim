// vbxe_palette.v - four palettes of 256 colors, 7 bits per component.
//
// Three 1024 x 7 RAMs, one per component, because CR, CG and CB each change one component of an
// entry at once. Read port: registered, one clock. On the ACEX 1K each RAM is two EABs.
// Palette 0 powers up with the laoo colors (pal0_*.hex, tools/gen_palette.py), 1-3 black.
`default_nettype none

module vbxe_palette (
    input  wire        clk,
    input  wire [2:0]  we,        // {R, G, B}
    input  wire [9:0]  waddr,     // {palette, color}
    input  wire [6:0]  wdata,
    input  wire [9:0]  raddr,
    output reg  [20:0] rdata      // {R, G, B}
);
    reg [6:0] pr [0:1023];
    reg [6:0] pg [0:1023];
    reg [6:0] pb [0:1023];

    integer i;
    initial begin
        for (i = 0; i < 1024; i = i + 1) begin
            pr[i] = 7'd0; pg[i] = 7'd0; pb[i] = 7'd0;
        end
`ifndef VBXE_EXTERNAL_PALETTE          // a host that loads palette 0 itself defines this
        $readmemh("pal0_r.hex", pr, 0, 255);
        $readmemh("pal0_g.hex", pg, 0, 255);
        $readmemh("pal0_b.hex", pb, 0, 255);
`endif
    end

    always @(posedge clk) begin
        if (we[2]) pr[waddr] <= wdata;
        if (we[1]) pg[waddr] <= wdata;
        if (we[0]) pb[waddr] <= wdata;
        rdata <= {pr[raddr], pg[raddr], pb[raddr]};
    end
endmodule

`default_nettype wire
