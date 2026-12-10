// vbxe_gtia.v - the core's rebuild of GTIA's picture.
//
// The VBXE never sees GTIA's output. It sees what GTIA sees: ANTIC's AN0-AN2 bus, every write to
// the GTIA registers, and the data bus during ANTIC's player/missile fetches. From those it
// recreates the playfield, player/missile and priority result for each color clock, so the
// overlay can be laid over it and the result sent out as RGB. GTIA itself still answers all reads
// (collisions, triggers, CONSOL), so none of that is here.
//
// Behavior follows the Altirra Hardware Reference Manual, chapter 6 (section numbers below), with
// the FX 1.26 changes from the VBXE programmer's manual:
//   6.2  horizontal counter resynchronised at the leading edge of horizontal blank
//   6.5  P/M shift registers: OR-reload on position match, two-bit size state machine
//        (state' = (state + 1) & size, shift on entering %00, lock-up with size %10),
//        DMA data taken from the bus: the first ANTIC cycle in horizontal blank is the missile
//        fetch, players follow two to five cycles after it; VDELAY masks loads on even lines
//   6.7  the priority equations (SP0-SP3, SF0-SF3, SB), fifth player, multicolor players
//   6.8  hires: priority sees PF2, the lit pixels take PF1's luminance on top of everything;
//        the hires flip-flop is cleared for the rest of the line by any GTIA mode
//   6.9  modes 9, 10, 11 (two color clocks per pixel; mode 10 one color clock later)
//   6.10 register write delays, in color clocks
// FX 1.26: with XCOLOR set, color register bit 0 is kept and hires lit pixels take the full PF1
// color with PF1's priority.
// Attribute map (FX manual "Color attribute map"): per-cell PF0-PF2 colors, the RES bit that
// swaps hires/lores interpretation, and the hires PF3 background mask.
//
// AN passes one register before use, so each color clock is processed with the next one's code
// in view: a GTIA-mode pixel needs both color clocks of its data, and this lets it line up with
// normal pixels. The picture comes out two color clocks after its AN code, as two hires halves.
`default_nettype none

module vbxe_gtia #(
    parameter [7:0] HBLANK_HPOS = 8'hDE,   // horizontal counter value at the start of horizontal blank
    parameter       D_COLOR  = 1,          // write delays in color clocks (6.10)
    parameter       D_PRIOR  = 2,
    parameter       D_GMODE  = 4,
    parameter       D_GRAF   = 3,
    parameter       D_POS    = 5,
    parameter       D_SIZE   = 4
) (
    input  wire        clk,
    input  wire        cc_en,              // one clk per color clock
    input  wire [2:0]  an,                 // AN0-AN2 for this color clock
    // GTIA register writes, as they land on the bus
    input  wire        we,
    input  wire [4:0]  waddr,
    input  wire [7:0]  wdata,
    // end of each machine cycle: who owned it and what was on the data bus
    input  wire        cyc_end,
    input  wire        cyc_antic,
    input  wire [7:0]  cyc_data,
    input  wire        xcolor,
    // attribute map, for this color clock
    input  wire        am_on,
    input  wire [7:0]  am_pf0,
    input  wire [7:0]  am_pf1,
    input  wire [7:0]  am_pf2,
    input  wire        am_res,
    input  wire [1:0]  am_mask,            // {left, right}: PF3 instead of PF2 as hires background
    // picture, one color clock behind
    output reg  [7:0]  col_l,
    output reg  [7:0]  col_r,
    output reg  [8:0]  lay_l,              // {BAK, PF3, PF2, PF1, PF0, P3, P2, P1, P0} that made col_l
    output reg  [8:0]  lay_r,
    output reg         blank,              // horizontal or vertical blank / sync
    output reg  [7:0]  hpos,               // horizontal position of the color clock being output
    output reg         vsync,
    output reg  [8:0]  line,               // scan line, 0 at the top as ANTIC counts it
    output reg         pal
);
    // ------------------------------------------------------------------ registers
    reg [7:0] hposp [0:3], hposm [0:3];
    reg [1:0] sizep [0:3];
    reg [7:0] sizem, grafm, vdelay, gractl, prior;
    reg [7:0] grafp [0:3];
    reg [7:0] colpm [0:3], colpf [0:3];
    reg [7:0] colbk;

    integer i;
    initial begin
        for (i = 0; i < 4; i = i + 1) begin
            hposp[i] = 0; hposm[i] = 0; sizep[i] = 0; grafp[i] = 0; colpm[i] = 0; colpf[i] = 0;
        end
        sizem = 0; grafm = 0; vdelay = 0; gractl = 0; prior = 0; colbk = 0;
    end

    // ------------------------------------------------------------------ write delay line
    // A write is held and applied after its register's delay D, counted in color clocks: it
    // enters stage 0, moves one stage per color clock, and is applied as it leaves stage D-1.
    // Each register group has a fixed delay, so it only ever takes data from one stage. Writes
    // are a machine cycle (two color clocks) apart, so a stage never holds two.
    localparam NS = 5;              // the longest delay
    reg       sv [0:NS-1];
    reg [4:0] sa [0:NS-1];
    reg [7:0] sd [0:NS-1];
    integer k;
    initial for (k = 0; k < NS; k = k + 1) begin sv[k] = 0; sa[k] = 0; sd[k] = 0; end

    // the write leaving stage D-1 at this color clock, if it is for a register with delay D
    function due;
        input       v;
        input [4:0] r;
        input integer d;
        reg [2:0] dl;
        begin
            if (r <= 5'h07)      dl = D_POS;         // HPOSP0-3, HPOSM0-3
            else if (r <= 5'h0C) dl = D_SIZE;        // SIZEP0-3, SIZEM
            else if (r <= 5'h11) dl = D_GRAF;        // GRAFP0-3, GRAFM
            else if (r <= 5'h1A) dl = D_COLOR;       // colors
            else if (r == 5'h1B) dl = D_PRIOR;       // PRIOR bits 0-5 (bits 6-7: D_GMODE)
            else                 dl = 1;             // VDELAY, GRACTL, ...
            due = v && (dl == d[2:0]);
        end
    endfunction

    wire       wp_v = sv[D_POS-1],   ws_v = sv[D_SIZE-1], wg_v = sv[D_GRAF-1], wc_v = sv[D_COLOR-1];
    wire       wr_v = sv[D_PRIOR-1], wm_v = sv[D_GMODE-1], w1_v = sv[0];
    wire [4:0] wp_a = sa[D_POS-1],   ws_a = sa[D_SIZE-1], wg_a = sa[D_GRAF-1], wc_a = sa[D_COLOR-1];
    wire [4:0] wr_a = sa[D_PRIOR-1], wm_a = sa[D_GMODE-1], w1_a = sa[0];
    wire [7:0] wp_d = sd[D_POS-1],   ws_d = sd[D_SIZE-1], wg_d = sd[D_GRAF-1], wc_d = sd[D_COLOR-1];
    wire [7:0] wr_d = sd[D_PRIOR-1], wm_d = sd[D_GMODE-1], w1_d = sd[0];

    // ------------------------------------------------------------------ horizontal / vertical
    reg  [2:0] cur, prv;          // AN for the color clock being processed, and the one before
    initial begin cur = 3'b010; prv = 3'b010; end
    wire an_hb    = (cur[2:1] == 2'b01);               // horizontal blank (with the hires/lores flag)
    wire an_blank = an_hb || (cur == 3'b001);         // ... or vertical sync
    // The horizontal counter runs free and is set by the step from display into horizontal blank.
    // ANTIC sends the blank code through the whole of a vertical blank line, so those lines have
    // no such step and are counted by the counter alone.
    wire hb_edge   = an_hb && !prev_blank;
    wire line_tick = hb_edge || (hc == HBLANK_HPOS && prev_blank && an_blank);
    wire vs_end    = prev_vs && (cur != 3'b001);
    reg  prev_blank, prev_vs, hires_ff;
    reg  [7:0] hc;               // horizontal counter of the color clock being processed
    reg  [8:0] lc, frame_len;    // scan line; lines in a frame
    reg  [8:0] since_vs;         // lines since the end of the last vertical sync, to tell PAL from NTSC
    initial begin
        prev_blank = 0; prev_vs = 0; hires_ff = 0; hc = 0; lc = 0; frame_len = 9'd262; since_vs = 0;
        line = 0; pal = 0; vsync = 0; blank = 1; hpos = 0;
    end

    // P/M fetch tracking, in machine cycles from the start of horizontal blank
    reg       in_hb, missile_seen;
    reg [2:0] since_m;
    initial begin in_hb = 0; missile_seen = 0; since_m = 0; end

    // ------------------------------------------------------------------ P/M shifters
    reg [7:0] psh [0:3];
    reg [1:0] pst [0:3];
    reg [1:0] msh [0:3];
    reg [1:0] mst [0:3];
    initial for (i = 0; i < 4; i = i + 1) begin psh[i] = 0; pst[i] = 0; msh[i] = 0; mst[i] = 0; end

    // object outputs for this color clock (combinational from the shifter step below)
    reg [3:0] p_on, m_on;
    reg [7:0] psh_n [0:3];
    reg [1:0] pst_n [0:3];
    reg [1:0] msh_n [0:3];
    reg [1:0] mst_n [0:3];
    always @(*) begin
        for (i = 0; i < 4; i = i + 1) begin
            if (hc == hposp[i]) begin
                psh_n[i] = psh[i] | grafp[i];
                pst_n[i] = 2'd0;
            end else begin
                pst_n[i] = (pst[i] + 2'd1) & sizep[i];
                psh_n[i] = (pst_n[i] == 2'd0) ? {psh[i][6:0], 1'b0} : psh[i];
            end
            p_on[i] = psh_n[i][7];
            if (hc == hposm[i]) begin
                msh_n[i] = msh[i] | grafm[2*i +: 2];
                mst_n[i] = 2'd0;
            end else begin
                mst_n[i] = (mst[i] + 2'd1) & sizem[2*i +: 2];
                msh_n[i] = (mst_n[i] == 2'd0) ? {msh[i][0], 1'b0} : msh[i];
            end
            m_on[i] = msh_n[i][1];
        end
    end

    // the color registers as the display sees them: bit 0 only with XCOLOR
    wire [7:0] cm = xcolor ? 8'hFF : 8'hFE;
    function [7:0] mix;
        input [8:0] s;
        input [7:0] c_pf0, c_pf1, c_pf2;
        begin
            mix = ({8{s[0]}} & colpm[0]) | ({8{s[1]}} & colpm[1]) | ({8{s[2]}} & colpm[2]) |
                  ({8{s[3]}} & colpm[3]) | ({8{s[4]}} & c_pf0) | ({8{s[5]}} & c_pf1) |
                  ({8{s[6]}} & c_pf2) | ({8{s[7]}} & colpf[3]) | ({8{s[8]}} & colbk);
            mix = mix & cm;
        end
    endfunction

    // ------------------------------------------------------------------ GTIA modes
    // a pixel is two color clocks: the even one carries the high bit pair, the odd one the low.
    // pfv is AN2 of the low half: outside the playfield (border, blank) a playfield or background
    // index shows as background, while the player indexes 0-3 still show (the border is P0).
    wire [3:0] nib9 = (hc[0] == 1'b0) ? {cur[1:0], an[1:0]} : {prv[1:0], cur[1:0]};
    wire       pfv9 = (hc[0] == 1'b0) ? an[2] : cur[2];
    reg  [3:0] nib10;            // mode 10 shows one color clock later
    reg        pfv10;
    initial begin nib10 = 0; pfv10 = 0; end
    reg  [3:0] gnib;

    // ------------------------------------------------------------------ the color clock
    wire [8:0] pri_l, pri_r;
    vbxe_prio u_pri_l (.p(pin | pin10), .pf(pf_l), .pri(prior[3:0]), .multi(prior[5]), .s(pri_l));
    vbxe_prio u_pri_r (.p(pin | pin10), .pf(pf_r), .pri(prior[3:0]), .multi(prior[5]), .s(pri_r));
    reg [7:0] o_l, o_r;
    reg [8:0] s_l, s_r;
    reg       pfa;
    reg [3:0] pf_l, pf_r, pin, pin10;
    reg [1:0] gmode;
    reg       lit_l, lit_r, eff_hires;
    reg [7:0] c0, c1, c2, bgc, litc;
    reg       p5;
    reg [3:0] mv;

    always @(*) begin
        gmode = prior[7:6];
        p5    = prior[4];
        // P/M inputs to the priority logic: missiles join their player unless fifth player
        pin = p_on | (p5 ? 4'b0000 : m_on);
        // playfield colors, possibly from the attribute map
        c0 = am_on ? am_pf0 : colpf[0];
        c1 = am_on ? am_pf1 : colpf[1];
        c2 = am_on ? am_pf2 : colpf[2];
        pfa = cur[2];
        gnib = (prior[7:6] == 2'b10) ? nib10 : nib9;
        eff_hires = hires_ff ^ (am_on & am_res);
        lit_l = 1'b0; lit_r = 1'b0;
        pf_l = 4'b0; pf_r = 4'b0;
        bgc = 8'h00; litc = 8'h00;
        pin10 = 4'b0;
        if (gmode != 2'b00) begin
            // modes 9 and 11: the playfield is background for priority; mode 10 below
            if (gmode == 2'b10) begin
                if (gnib[3:2] == 2'b00)      pin10 = 4'b0001 << gnib[1:0];
                else if (gnib[3:2] != 2'b10 && pfv10) begin pf_l = 4'b0001 << gnib[1:0]; pf_r = pf_l; end
            end
            if (p5 && |m_on) begin pf_l[3] = 1'b1; pf_r[3] = 1'b1; end
        end else if (hires_ff && !eff_hires) begin
            // hires data shown as color-clock pixels (RES): bit pair -> PF0, PF1, PF2, PF3
            if (pfa) begin pf_l = 4'b0001 << cur[1:0]; pf_r = pf_l; end
            if (p5 && |m_on) begin pf_l[3] = 1'b1; pf_r[3] = 1'b1; end
        end else if (eff_hires) begin
            // hires: the playfield area is PF2 to the priority logic; lit half pixels are PF1 with XCOLOR
            if (hires_ff) begin
                lit_l = pfa & cur[1];
                lit_r = pfa & cur[0];
            end else begin
                // lores data shown as hires (RES): BAK -> 00, PF0 -> 01, PF1 -> 10, PF2/PF3 -> 11.
                // Every pixel of a RES cell is hires playfield, so background is the hires
                // background (PF2, or PF3 by the mask) rather than COLBK.
                lit_l = pfa & (cur[1:0] != 2'b00);
                lit_r = pfa & (cur[1:0] != 2'b01);
            end
            if (pfa || !hires_ff) begin
                pf_l = (xcolor && lit_l) ? 4'b0010 : 4'b0100;
                pf_r = (xcolor && lit_r) ? 4'b0010 : 4'b0100;
            end
            if (p5 && |m_on) begin pf_l[3] = 1'b1; pf_r[3] = 1'b1; end
        end else begin
            if (pfa) begin pf_l = 4'b0001 << cur[1:0]; pf_r = pf_l; end
            if (p5 && |m_on) begin pf_l[3] = 1'b1; pf_r[3] = 1'b1; end
        end

        s_l = pri_l;
        s_r = pri_r;

        // hires background: PF2, or PF3 where the attribute map's mask says so
        bgc  = c2;
        litc = c1;
        o_l = mix(s_l, c0, c1, am_on && eff_hires && am_mask[1] ? colpf[3] : c2);
        o_r = mix(s_r, c0, c1, am_on && eff_hires && am_mask[0] ? colpf[3] : c2);
        if (eff_hires && gmode == 2'b00 && !xcolor) begin
            // the lit pixels impress PF1's luminance on whatever won priority
            if (lit_l) o_l = {o_l[7:4], litc[3:1], 1'b0};
            if (lit_r) o_r = {o_r[7:4], litc[3:1], 1'b0};
        end
        if (gmode == 2'b01 || gmode == 2'b11) begin
            // background or fifth player carry the playfield's luminance (9) or hue (11)
            if (s_l[8] || (s_l[7] && !(|pin))) begin
                if (gmode == 2'b01) begin
                    o_l = o_l | {4'h0, gnib};
                end else begin
                    o_l = {o_l[7:4] | gnib, (gnib == 4'h0) ? 4'h0 : o_l[3:0]};
                end
                o_r = o_l;
            end
        end
        mv = m_on;
    end

    always @(posedge clk) begin
        if (cc_en) begin
            prv <= cur;
            cur <= an;
            nib10 <= nib9;
            pfv10 <= pfv9;
            // --- registers: apply the writes that are due, then move the delay line on
            if (wp_v && wp_a <= 5'h07 && due(1'b1, wp_a, D_POS)) begin
                if (!wp_a[2]) hposp[wp_a[1:0]] <= wp_d; else hposm[wp_a[1:0]] <= wp_d;
            end
            if (ws_v && ws_a >= 5'h08 && ws_a <= 5'h0C && due(1'b1, ws_a, D_SIZE)) begin
                if (ws_a == 5'h0C) sizem <= ws_d; else sizep[ws_a[1:0]] <= ws_d[1:0];
            end
            if (wg_v && wg_a >= 5'h0D && wg_a <= 5'h11 && due(1'b1, wg_a, D_GRAF)) begin
                if (wg_a == 5'h11) grafm <= wg_d; else grafp[wg_a[1:0] - 2'd1] <= wg_d;   // $0D is GRAFP0
            end
            if (wc_v && wc_a >= 5'h12 && wc_a <= 5'h1A && due(1'b1, wc_a, D_COLOR)) begin
                if (wc_a == 5'h1A)      colbk <= wc_d;
                else if (wc_a <= 5'h15) colpm[wc_a[1:0] - 2'd2] <= wc_d;               // $12 is COLPM0
                else                    colpf[wc_a[1:0] - 2'd2] <= wc_d;               // $16 is COLPF0
            end
            if (wr_v && wr_a == 5'h1B) prior[5:0] <= wr_d[5:0];
            if (wm_v && wm_a == 5'h1B) prior[7:6] <= wm_d[7:6];
            if (w1_v && due(1'b1, w1_a, 1)) begin
                if (w1_a == 5'h1C) vdelay <= w1_d;
                if (w1_a == 5'h1D) gractl <= w1_d;
            end
            for (i = 1; i < NS; i = i + 1) begin
                sv[i] <= sv[i-1]; sa[i] <= sa[i-1]; sd[i] <= sd[i-1];
            end
            sv[0] <= 1'b0;

            // --- horizontal counter and blanking
            prev_blank <= an_blank;
            prev_vs    <= (cur == 3'b001);
            if (hb_edge)                                    // this color clock is HBLANK_HPOS
                hc <= HBLANK_HPOS + 8'd1;
            else
                hc <= (hc == 8'd227) ? 8'd0 : hc + 8'd1;
            if (cur == 3'b010) hires_ff <= 1'b0;
            if (cur == 3'b011) hires_ff <= 1'b1;
            if (prior[7:6] != 2'b00) hires_ff <= 1'b0;

            // --- vertical. The line number steps at the start of horizontal blank, so during the
            // blank (where the P/M fetches happen) it is already the coming line. Vertical sync is
            // lines 251-253 (NTSC) or 275-277 (PAL): where the sync code ends, line 254 / 278 is
            // starting or has just started. The lines between two sync ends tell PAL from NTSC.
            if (line_tick) begin
                if (lc + 9'd1 >= frame_len) lc <= 9'd0; else lc <= lc + 9'd1;
                if (since_vs != 9'h1FF) since_vs <= since_vs + 9'd1;
            end
            if (vs_end) begin
                if (since_vs > 9'd100) begin
                    frame_len <= (since_vs > 9'd287) ? 9'd312 : 9'd262;
                    pal       <= (since_vs > 9'd287);
                    lc        <= (since_vs > 9'd287) ? 9'd278 : 9'd254;
                end else
                    lc        <= pal ? 9'd278 : 9'd254;
                since_vs <= 9'd0;
            end

            // --- P/M shifters
            for (i = 0; i < 4; i = i + 1) begin
                psh[i] <= psh_n[i]; pst[i] <= pst_n[i];
                msh[i] <= msh_n[i]; mst[i] <= mst_n[i];
            end

            // --- output, one color clock behind
            col_l <= o_l; col_r <= o_r; lay_l <= s_l; lay_r <= s_r;
            blank <= an_blank;
            vsync <= (cur == 3'b001);
            hpos  <= hc;
            line  <= lc;
        end

        // --- P/M DMA from the bus (6.5)
        if (cyc_end) begin
            if (an_hb && !in_hb) begin in_hb <= 1'b1; missile_seen <= 1'b0; since_m <= 3'd0; end
            if (!an_hb) in_hb <= 1'b0;
            if (an_hb) begin
                if (!missile_seen) begin
                    if (cyc_antic) begin
                        missile_seen <= 1'b1;
                        since_m <= 3'd0;
                        if (gractl[0])
                            for (i = 0; i < 4; i = i + 1)
                                if (!vdelay[i] || lc[0]) grafm[2*i +: 2] <= cyc_data[2*i +: 2];
                    end
                end else if (since_m < 3'd6) begin
                    since_m <= since_m + 3'd1;
                    // players at two to five cycles after the missile fetch
                    if (gractl[1] && since_m >= 3'd1 && since_m <= 3'd4)
                        if (!vdelay[4 + since_m - 1] || lc[0]) grafp[since_m - 1] <= cyc_data;
                end
            end
        end

        if (we) begin
            sv[0] <= 1'b1; sa[0] <= waddr; sd[0] <= wdata;
        end
    end

    wire unused = &{1'b0, bgc, mv};
endmodule

`default_nettype wire
