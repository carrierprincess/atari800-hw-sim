// vbxe_prio.v - GTIA playfield / player priority logic.
//
// The equations are those of the Altirra Hardware Reference Manual, section 6.7 ("The exact logic
// used by GTIA for resolving playfield and player/missile priorities"). The outputs say which color
// registers contribute to the pixel; the color is the OR of them, and none at all is black.
`default_nettype none

module vbxe_prio (
    input  wire [3:0] p,       // P0-P3 (missiles included unless fifth player)
    input  wire [3:0] pf,      // PF0-PF3 (the fifth player counts as PF3)
    input  wire [3:0] pri,     // PRIOR bits 0-3
    input  wire       multi,   // PRIOR bit 5
    output wire [8:0] s        // {SB, SF3, SF2, SF1, SF0, SP3, SP2, SP1, SP0}
);
    wire p01 = p[0] | p[1],       p23 = p[2] | p[3];
    wire pf01 = pf[0] | pf[1],    pf23 = pf[2] | pf[3];
    wire pri01 = pri[0] | pri[1], pri12 = pri[1] | pri[2];
    wire pri23 = pri[2] | pri[3], pri03 = pri[0] | pri[3];

    wire sp0 = p[0] & ~(pf01 & pri23) & ~(pri[2] & pf23);
    wire sp1 = p[1] & ~(pf01 & pri23) & ~(pri[2] & pf23) & (~p[0] | multi);
    wire sp2 = p[2] & ~p01 & ~(pf23 & pri12) & ~(pf01 & ~pri[0]);
    wire sp3 = p[3] & ~p01 & ~(pf23 & pri12) & ~(pf01 & ~pri[0]) & (~p[2] | multi);
    wire sf3 = pf[3] & ~(p23 & pri03) & ~(p01 & ~pri[2]);
    wire sf0 = pf[0] & ~(p23 & pri[0]) & ~(p01 & pri01) & ~sf3;
    wire sf1 = pf[1] & ~(p23 & pri[0]) & ~(p01 & pri01) & ~sf3;
    wire sf2 = pf[2] & ~(p23 & pri03) & ~(p01 & ~pri[2]) & ~sf3;
    wire sb  = ~p01 & ~p23 & ~pf01 & ~pf23;

    assign s = {sb, sf3, sf2, sf1, sf0, sp3, sp2, sp1, sp0};
endmodule

`default_nettype wire
