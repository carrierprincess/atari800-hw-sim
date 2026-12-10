// vbxe_video.v - the extended display: XDL, overlay, attribute map, and the final color.
//
// Everything is timed from the GTIA rebuild's output: hpos/line say which color clock col_l/col_r
// and lay_l/lay_r belong to, and each color clock is four clk14 (sub-pixel ph[1:0]).
//
// Line schedule. When the GTIA's output reaches $DE (horizontal blank) on line N:
//   - the state the XDL set up for line N+1 (W) is copied to the display state (D);
//   - W is moved on past line N+1: the overlay address steps by OVSTEP (in text mode only after
//     the eighth row of a character line or the last line of the XDL entry), the attribute map
//     row counts on and the map address steps by its step after the last row of a cell;
//   - the XDL entry for line N+2 is read if the previous entry has run out (RPTL), and then the
//     attribute map row for line N+2 (172 bytes) if a new row starts or the map was reloaded.
//     The map is double-buffered, so line N+1 can keep showing the previous row meanwhile.
// The XDL is in effect on lines 8-247. Per-frame defaults are set before line 8; XDL_ADR and the
// XDL enable are taken at vertical sync.
//
// Memory. The overlay asks for the SRAM in odd phases (so it gets the even slots), up to two
// reads per color clock, into a 16-byte ring that runs ahead of the beam. The XDL and the
// attribute map use the x client, which takes whatever slot is free.
//
// Attribute cells are applied to whole color clocks: a cell boundary inside a color clock takes
// effect from the next one (the PF2/PF3 mask bits are still per half color clock).
`default_nettype none

module vbxe_video (
    input  wire        clk,
    input  wire [2:0]  ph,
    input  wire        cc_en,
    // GTIA rebuild output
    input  wire [7:0]  g_hpos,
    input  wire [8:0]  g_line,
    input  wire        g_vsync,
    input  wire        g_blank,
    input  wire [7:0]  g_col_l,
    input  wire [7:0]  g_col_r,
    input  wire [8:0]  g_lay_l,
    input  wire [8:0]  g_lay_r,
    // attribute map to the GTIA rebuild, for the color clock it is working on (g_hpos + 1)
    output reg         am_on,
    output reg  [7:0]  am_pf0,
    output reg  [7:0]  am_pf1,
    output reg  [7:0]  am_pf2,
    output reg         am_res,
    output reg  [1:0]  am_mask,
    // registers
    input  wire        xdl_enabled,
    input  wire [18:0] xdl_adr,
    input  wire        no_trans,
    input  wire        trans15,
    input  wire [7:0]  colmask,
    input  wire        colclr,
    input  wire [7:0]  prio0, prio1, prio2, prio3,
    output reg  [7:0]  coldetect,
    // VRAM: overlay
    output reg         v_req,
    output reg  [18:0] v_addr,
    input  wire        v_gnt,
    input  wire        v_ack,
    // VRAM: XDL and attribute map
    output wire        x_req,
    output wire [18:0] x_addr,
    input  wire        x_gnt,
    input  wire        x_ack,
    input  wire [7:0]  rdata,
    // to the palette: {palette, color}, one per clk14
    output reg  [9:0]  pix,
    output reg         pix_blank
);
    localparam [2:0] M_OFF = 3'd0, M_LR = 3'd1, M_SR = 3'd2, M_HR = 3'd3, M_TX = 3'd4;

    // ------------------------------------------------------------------ XDL state (W)
    reg        w_active, w_rep_inf, w_attr_on, w_abuf;
    reg [8:0]  w_rep;
    reg [2:0]  w_mode;
    reg [1:0]  w_width;                 // 0 narrow, 1 normal, 2 wide
    reg [18:0] w_ovadr, w_aadr, xptr;
    reg [11:0] w_ovstep, w_astep;
    reg [2:0]  w_ovhs, w_ovvs, w_trow;
    reg [7:0]  w_chbase, w_mainpri;
    reg [4:0]  w_ahs, w_avs, w_aw, w_ah, w_arow;
    reg [1:0]  w_pfpal, w_ovpal;

    // display state (D) for the line being shown
    reg        d_attr_on, d_abuf;
    reg [2:0]  d_mode;
    reg [1:0]  d_width;
    reg [2:0]  d_ovhs, d_trow;
    reg [7:0]  d_chbase, d_mainpri;
    reg [4:0]  d_ahs, d_aw;
    reg [1:0]  d_pfpal, d_ovpal;

    // XDL_ADR and the enable, taken at vertical sync
    reg        en_l = 1'b0, vs_q = 1'b0;
    reg [18:0] base_l = 19'd0;

    initial begin
        w_active = 0; w_rep_inf = 1; w_attr_on = 0; w_abuf = 0; w_rep = 9'd1; w_mode = M_OFF;
        w_width = 2'd1; w_ovadr = 0; w_aadr = 0; xptr = 0; w_ovstep = 0; w_astep = 0;
        w_ovhs = 0; w_ovvs = 0; w_trow = 0; w_chbase = 0; w_mainpri = 8'hFF;
        w_ahs = 0; w_avs = 0; w_aw = 5'd7; w_ah = 5'd7; w_arow = 0; w_pfpal = 0; w_ovpal = 2'd1;
        d_attr_on = 0; d_abuf = 0; d_mode = M_OFF; d_width = 2'd1; d_ovhs = 0;
        d_trow = 0; d_chbase = 0; d_mainpri = 8'hFF; d_ahs = 0; d_aw = 5'd7; d_pfpal = 0; d_ovpal = 2'd1;
        coldetect = 8'h00; pix = 10'd0; pix_blank = 1'b1;
        am_on = 0; am_pf0 = 0; am_pf1 = 0; am_pf2 = 0; am_res = 0; am_mask = 0;
        v_req = 0; v_addr = 0;
    end

    // overlay window per width, in color clocks
    function [7:0] win_l(input [1:0] w);
        win_l = (w == 2'd0) ? 8'h40 : (w == 2'd1) ? 8'h30 : 8'h2C;
    endfunction
    function [7:0] win_r(input [1:0] w);
        win_r = (w == 2'd0) ? 8'hC0 : (w == 2'd1) ? 8'hD0 : 8'hD4;
    endfunction
    function in_xdl(input [8:0] l);
        in_xdl = (l >= 9'd8) && (l < 9'd248);
    endfunction

    // XDL data blocks in order: 0 XDLC lo, 1 XDLC hi, 2 RPTL, 3-7 OVADR, 8-9 OVSCRL, 10 CHBASE,
    // 11-15 MAPADR, 16-19 MAPPAR, 20-21 OVATT, 22 done
    // the step after s: the next byte of the same block, or the first byte of the next block
    // that is present
    function [4:0] next_step(input [4:0] s, input [7:0] c1, input [7:0] c2);
        reg [6:0] p;        // blocks present: RPTL, OVADR, OVSCRL, CHBASE, MAPADR, MAPPAR, OVATT
        reg [6:0] after;    // blocks after the one s is in
        begin
            p = {c2[3], c2[2], c2[1], c2[0], c1[7], c1[6], c1[5]};
            after = (s <= 5'd1)  ? 7'b1111111 : (s == 5'd2)  ? 7'b1111110 :
                    (s <= 5'd7)  ? 7'b1111100 : (s <= 5'd9)  ? 7'b1111000 :
                    (s == 5'd10) ? 7'b1110000 : (s <= 5'd15) ? 7'b1100000 :
                    (s <= 5'd19) ? 7'b1000000 : 7'b0000000;
            p = p & after;
            if (s == 5'd0 || (s >= 5'd3 && s <= 5'd6) || s == 5'd8 || (s >= 5'd11 && s <= 5'd14) ||
                (s >= 5'd16 && s <= 5'd18) || s == 5'd20)
                next_step = s + 5'd1;
            else
                next_step = p[0] ? 5'd2 : p[1] ? 5'd3 : p[2] ? 5'd8 : p[3] ? 5'd10 :
                            p[4] ? 5'd11 : p[5] ? 5'd16 : p[6] ? 5'd20 : 5'd22;
        end
    endfunction

    // ------------------------------------------------------------------ line events
    reg  [7:0] hp_q = 8'h00;
    always @(posedge clk) hp_q <= g_hpos;
    wire       line_end = (g_hpos == 8'hDE) && (hp_q != 8'hDE);
    wire [8:0] l_next = g_line + 9'd1;      // the line about to be shown
    wire [8:0] l_fetch = g_line + 9'd2;     // the line the XDL is read for now

    // ------------------------------------------------------------------ XDL / map reader
    localparam [2:0] J_IDLE = 3'd0, J_BEGIN0 = 3'd1, J_BEGIN = 3'd2, J_RD = 3'd3, J_FIN = 3'd4,
                     J_CHKMAP = 3'd5, J_MAP = 3'd6;
    reg [2:0]  jst = J_IDLE;
    reg [8:0]  jline = 9'd0;
    reg [4:0]  fstep = 5'd0;
    reg [7:0]  x1 = 8'h00, x2 = 8'h00;
    reg        xwait = 1'b0, reload = 1'b0;
    reg [7:0]  acnt = 8'd0;
    reg [7:0]  abuf [0:511];            // two map rows of 43 cells x 4 bytes

    assign x_req  = (jst == J_RD || jst == J_MAP) && !xwait;
    reg [18:0] mptr = 19'd0;            // map row read pointer
    assign x_addr = (jst == J_MAP) ? mptr : xptr;

    // mode from XDLC: TMON -> text; GMON -> SR, HR or LR; both, or GMON with HR+LR -> off
    function [2:0] xmode(input [1:0] tg, input [1:0] hl);
        xmode = (tg == 2'b01) ? M_TX :
                (tg == 2'b10) ? ((hl == 2'b00) ? M_SR : (hl == 2'b01) ? M_HR : (hl == 2'b10) ? M_LR : M_OFF) :
                M_OFF;
    endfunction

    wire [4:0] arow_n = w_arow + 5'd1;

    always @(posedge clk) begin
        vs_q <= g_vsync;
        if (g_vsync && !vs_q) begin en_l <= xdl_enabled; base_l <= xdl_adr; end

        if (line_end) begin
            // display state for line l_next
            d_mode    <= in_xdl(l_next) ? w_mode : M_OFF;
            d_attr_on <= in_xdl(l_next) & w_attr_on;
            d_abuf <= w_abuf; d_width <= w_width; d_ovhs <= w_ovhs;
            d_trow <= w_trow; d_chbase <= w_chbase; d_mainpri <= w_mainpri; d_ahs <= w_ahs;
            d_aw <= w_aw; d_pfpal <= w_pfpal; d_ovpal <= w_ovpal;
            // move W past line l_next
            if (in_xdl(l_next)) begin
                if (w_mode != M_OFF && (w_mode != M_TX || (!w_rep_inf && w_rep == 9'd1) || w_trow == 3'd7))
                    w_ovadr <= w_ovadr + {7'd0, w_ovstep};
                if (w_attr_on) begin
                    if ({1'b0, arow_n} == {1'b0, w_ah} + 6'd1) begin
                        w_arow <= 5'd0;
                        w_aadr <= w_aadr + {7'd0, w_astep};
                    end else
                        w_arow <= arow_n;
                end
            end
            jline <= l_fetch;
            jst   <= J_BEGIN0;
            xwait <= 1'b0;
        end else case (jst)
            J_BEGIN0: begin
                if (jline == 9'd8) begin            // start of the frame's XDL
                    w_active <= en_l; xptr <= base_l; w_rep <= 9'd1; w_rep_inf <= 1'b0;
                    w_width <= 2'd1; w_mode <= M_OFF; w_pfpal <= 2'd0; w_ovpal <= 2'd1;
                    w_attr_on <= 1'b0; w_aw <= 5'd7; w_ah <= 5'd7; w_ahs <= 5'd0; w_avs <= 5'd0;
                    w_ovhs <= 3'd0; w_ovvs <= 3'd0; w_mainpri <= 8'hFF;
                end
                jst <= in_xdl(jline) ? J_BEGIN : J_IDLE;
            end
            J_BEGIN: begin
                reload <= 1'b0;
                if (w_rep_inf || w_rep != 9'd1) begin       // the entry repeats
                    if (!w_rep_inf) w_rep <= w_rep - 9'd1;
                    w_trow <= w_trow + 3'd1;
                    jst <= J_CHKMAP;
                end else if (!w_active) begin
                    w_rep_inf <= 1'b1; w_attr_on <= 1'b0; w_mode <= M_OFF;
                    jst <= J_IDLE;
                end else begin
                    fstep <= 5'd0;
                    jst <= J_RD;
                end
            end
            J_RD: begin
                if (x_gnt) xwait <= 1'b1;
                if (x_ack) begin
                    xwait <= 1'b0;
                    xptr  <= xptr + 19'd1;
                    case (fstep)
                        5'd0: x1 <= rdata;
                        5'd1: begin
                            x2 <= rdata;
                            if (x1[2])            w_mode <= M_OFF;
                            else if (|x1[1:0])    w_mode <= xmode(x1[1:0], rdata[5:4]);
                            if (x1[4])            w_attr_on <= 1'b0;
                            else if (x1[3]) begin w_attr_on <= 1'b1; reload <= 1'b1; end
                            w_rep <= 9'd0;
                        end
                        5'd2:  w_rep <= {1'b0, rdata};
                        5'd3:  w_ovadr[7:0]   <= rdata;
                        5'd4:  w_ovadr[15:8]  <= rdata;
                        5'd5:  w_ovadr[18:16] <= rdata[2:0];
                        5'd6:  w_ovstep[7:0]  <= rdata;
                        5'd7:  w_ovstep[11:8] <= rdata[3:0];
                        5'd8:  w_ovhs <= rdata[2:0];
                        5'd9:  w_ovvs <= rdata[2:0];
                        5'd10: w_chbase <= rdata;
                        5'd11: begin w_aadr[7:0] <= rdata; reload <= 1'b1; end
                        5'd12: w_aadr[15:8]  <= rdata;
                        5'd13: w_aadr[18:16] <= rdata[2:0];
                        5'd14: w_astep[7:0]  <= rdata;
                        5'd15: w_astep[11:8] <= rdata[3:0];
                        5'd16: w_ahs <= rdata[4:0];
                        5'd17: w_avs <= rdata[4:0];
                        5'd18: w_aw  <= rdata[4:0];
                        5'd19: w_ah  <= rdata[4:0];
                        5'd20: begin
                            w_width <= (rdata[1:0] == 2'b11) ? 2'd0 : rdata[1:0];
                            w_pfpal <= rdata[7:6];
                            w_ovpal <= rdata[5:4];
                        end
                        5'd21: w_mainpri <= rdata;
                        default: ;
                    endcase
                    begin : nx
                        reg [4:0] ns;
                        ns = next_step(fstep, (fstep == 5'd0) ? rdata : x1, (fstep == 5'd1) ? rdata : x2);
                        fstep <= ns;
                        if (ns == 5'd22) jst <= J_FIN;
                    end
                end
            end
            J_FIN: begin
                w_rep <= w_rep + 9'd1;
                if (x2[7]) w_active <= 1'b0;
                w_trow <= w_ovvs;
                if (reload) w_arow <= w_avs;
                jst <= J_CHKMAP;
            end
            J_CHKMAP: begin
                acnt <= 8'd0;
                mptr <= w_aadr;
                jst  <= (w_attr_on && (reload || w_arow == 5'd0)) ? J_MAP : J_IDLE;
            end
            J_MAP: begin
                if (x_gnt) xwait <= 1'b1;
                if (x_ack) begin
                    xwait <= 1'b0;
                    abuf[{~w_abuf, acnt}] <= rdata;
                    acnt <= acnt + 8'd1;
                    mptr <= mptr + 19'd1;
                    if (acnt == 8'd171) begin
                        w_abuf <= ~w_abuf;
                        jst <= J_IDLE;
                    end
                end
            end
            default: ;
        endcase
    end

    // ------------------------------------------------------------------ overlay fetch
    wire [7:0] xl = win_l(d_width);
    wire [7:0] xr = win_r(d_width);
    wire [7:0] ww = xr - xl;                            // window width in color clocks
    wire       textm = (d_mode == M_TX);
    // amount to fetch: bytes (bitmap modes) or characters (text)
    wire [9:0] total = (d_mode == M_LR) ? {2'd0, ww} :
                       textm ? ({3'd0, ww[7:1]} + ((d_ovhs != 3'd0) ? 10'd1 : 10'd0)) :
                       {1'b0, ww, 1'b0};
    // what the beam has used up so far
    wire       past_l = (g_hpos >= xl) && (g_hpos < 8'hDE);
    wire [7:0] bx = past_l ? (g_hpos - xl) : 8'd0;
    wire [9:0] used = (d_mode == M_LR) ? {2'd0, bx} :
                      textm ? ({2'd0, bx} * 10'd4 + {7'd0, d_ovhs}) >> 3 :
                      {1'b0, bx, 1'b0};

    reg [18:0] fptr = 19'd0;        // overlay read pointer
    reg        fon = 1'b0;          // fetching for this line
    reg [9:0]  fcnt = 10'd0;        // bytes or characters asked for
    reg [1:0]  fsub = 2'd0;         // text: 0 name, 1 attribute, 2 font
    reg [9:0]  acnt_v = 10'd0;      // bytes or characters received
    reg [1:0]  asub = 2'd0;
    reg [7:0]  tname = 8'h00;
    reg [7:0]  ring [0:15];

    wire [9:0] ahead = fcnt - used;
    wire       may = fon && (fcnt < total) &&
                     (textm ? (fsub != 2'd0 || ahead < 10'd6) : (ahead < 10'd12));

    always @(*) begin
        v_req  = may && ph[0];
        v_addr = (textm && fsub == 2'd2) ? {d_chbase, tname, d_trow} : fptr;
    end

    always @(posedge clk) begin
        if (line_end) begin
            fon <= 1'b0; fcnt <= 10'd0; fsub <= 2'd0; acnt_v <= 10'd0; asub <= 2'd0;
            fptr <= w_ovadr;        // the address the line about to be shown starts at
        end else begin
            if (cc_en && g_hpos + 8'd9 == xl && d_mode != M_OFF) fon <= 1'b1;
            if (v_gnt) begin
                if (!(textm && fsub == 2'd2)) fptr <= fptr + 19'd1;
                if (textm) begin
                    if (fsub == 2'd2) begin fsub <= 2'd0; fcnt <= fcnt + 10'd1; end
                    else fsub <= fsub + 2'd1;
                end else
                    fcnt <= fcnt + 10'd1;
            end
            if (v_ack) begin
                if (textm) begin
                    case (asub)
                        2'd0: tname <= rdata;
                        2'd1: ring[{acnt_v[2:0], 1'b1}] <= rdata;
                        default: ring[{acnt_v[2:0], 1'b0}] <= rdata;
                    endcase
                    if (asub == 2'd2) begin asub <= 2'd0; acnt_v <= acnt_v + 10'd1; end
                    else asub <= asub + 2'd1;
                end else begin
                    ring[acnt_v[3:0]] <= rdata;
                    acnt_v <= acnt_v + 10'd1;
                end
            end
        end
    end

    // ------------------------------------------------------------------ overlay pixel
    wire [1:0] sub = ph[1:0];
    wire       in_win = (d_mode != M_OFF) && (g_hpos >= xl) && (g_hpos < xr);
    wire [7:0] ox = g_hpos - xl;
    reg  [7:0] ov_c;
    reg        ov_opaque;
    always @(*) begin : ovpix
        reg [8:0] bi;
        reg [9:0] p;
        reg [6:0] k;
        reg [7:0] fnt, att;
        reg       lit;
        bi = 9'd0; p = 10'd0; k = 7'd0; fnt = 8'h00; att = 8'h00; lit = 1'b0;
        ov_c = 8'h00; ov_opaque = 1'b0;
        case (d_mode)
            M_LR: begin
                ov_c = ring[ox[3:0]];
                ov_opaque = no_trans || (ov_c != 8'h00 && !(trans15 && ov_c[3:0] == 4'hF));
            end
            M_SR, M_HR: begin
                bi = {ox, sub[1]};
                ov_c = ring[bi[3:0]];
                if (d_mode == M_HR) ov_c = {4'h0, sub[0] ? ov_c[3:0] : ov_c[7:4]};
                ov_opaque = no_trans || (ov_c != 8'h00 && !(trans15 && ov_c[3:0] == 4'hF));
            end
            M_TX: begin
                p   = {ox, sub} + {7'd0, d_ovhs};
                k   = p[9:3];
                fnt = ring[{k[2:0], 1'b0}];
                att = ring[{k[2:0], 1'b1}];
                lit = fnt[3'd7 - p[2:0]];
                ov_c = lit ? {1'b0, att[6:0]} : {1'b1, att[7] ? att[6:0] : 7'd0};
                ov_opaque = no_trans || ((lit || att[7]) && !(trans15 && ov_c[3:0] == 4'hF));
            end
            default: ;
        endcase
        if (!in_win) ov_opaque = 1'b0;
    end

    // ------------------------------------------------------------------ attribute map cells
    // Cell counters for the color clock the GTIA is working on (g_hpos + 1). Offsets are in half
    // color clocks (ANTIC hires pixels); inner may start negative when the scroll is at least the
    // cell width (the first cell then reaches further left).
    wire [5:0] cw = {1'b0, d_aw} + 6'd1;
    reg  [6:0] inner = 7'd0;                // signed
    reg  [5:0] acell = 6'd0;
    reg        in_map = 1'b0;
    reg  [7:0] c_pf0, c_pf1, c_pf2, c_ctl, n_pf0, n_pf1, n_pf2, n_ctl;
    // loader: reads the four bytes of cell ld_cell into the current (ld_cur) or next cell
    // registers, one byte per clock (the buffer read is registered, so each byte lands a clock
    // after its address). Loading the current cell goes on to load the next one.
    reg  [2:0] ld = 3'd0;                   // 0 idle, 1-5 busy
    reg        ld_cur = 1'b0;
    reg  [5:0] ld_cell = 6'd0;
    reg  [7:0] ab_q = 8'h00;
    wire [1:0] ld_b = ld[1:0] - 2'd1;       // byte addressed this clock (ld 1-4)
    wire [7:0] ab_a = {ld_cell, ld_b};
    wire [7:0] gp2 = g_hpos + 8'd2;
    reg        line_end_q = 1'b0;

    initial begin
        c_pf0 = 0; c_pf1 = 0; c_pf2 = 0; c_ctl = 0; n_pf0 = 0; n_pf1 = 0; n_pf2 = 0; n_ctl = 0;
    end

    always @(posedge clk) begin
        line_end_q <= line_end;
        ab_q <= abuf[{d_abuf, ab_a}];
        if (ld != 3'd0) begin
            if (ld >= 3'd2)
                case ({ld_cur, ld[1:0] - 2'd2})
                    3'b000: n_pf0 <= ab_q;  3'b001: n_pf1 <= ab_q;
                    3'b010: n_pf2 <= ab_q;  3'b011: n_ctl <= ab_q;
                    3'b100: c_pf0 <= ab_q;  3'b101: c_pf1 <= ab_q;
                    3'b110: c_pf2 <= ab_q;  default: c_ctl <= ab_q;
                endcase
            if (ld == 3'd5) begin
                if (ld_cur) begin ld_cur <= 1'b0; ld_cell <= ld_cell + 6'd1; ld <= 3'd1; end
                else ld <= 3'd0;
            end else
                ld <= ld + 3'd1;
        end
        if (line_end_q) begin                   // the new line's map row: cells 0 and 1
            ld_cell <= 6'd0; ld_cur <= 1'b1; ld <= 3'd1;
        end
        if (line_end) in_map <= 1'b0;
        else if (cc_en) begin
            if (gp2 == xl && d_attr_on) begin
                in_map <= 1'b1;
                acell   <= 6'd0;
                inner  <= (d_ahs >= d_aw + 5'd1) ? {2'b00, d_ahs} - 7'd32 : {2'b00, d_ahs};
            end else if (in_map) begin
                if ($signed(inner) + 7'sd2 >= $signed({1'b0, cw})) begin
                    inner <= inner + 7'd2 - {1'b0, cw};
                    acell  <= acell + 6'd1;
                    c_pf0 <= n_pf0; c_pf1 <= n_pf1; c_pf2 <= n_pf2; c_ctl <= n_ctl;
                    ld_cell <= acell + 6'd2; ld_cur <= 1'b0; ld <= 3'd1;
                    if (acell == 6'd42) in_map <= 1'b0;
                end else
                    inner <= inner + 7'd2;
                if (gp2 == xr) in_map <= 1'b0;
            end
        end
    end

    // mask bit for an offset in the acell: 1, 2 or 4 half color clocks per bit
    function mbit(input [7:0] m, input [6:0] off, input [5:0] w);
        reg [6:0] q;
        begin
            q = (w > 6'd16) ? {2'b00, off[6:2]} : (w > 6'd8) ? {1'b0, off[6:1]} : off;
            mbit = m[3'd7 - q[2:0]];
        end
    endfunction

    wire [6:0] inner_r = inner + 7'd1;
    wire       r_next  = $signed(inner_r) >= $signed({1'b0, cw});
    always @(*) begin
        am_on   = in_map;
        am_pf0  = c_pf0;
        am_pf1  = c_pf1;
        am_pf2  = c_pf2;
        am_res  = c_ctl[2];
        am_mask = {mbit(c_pf0, inner, cw), r_next ? n_pf0[7] : mbit(c_pf0, inner_r, cw)};
    end

    // per color clock attributes, lined up with the GTIA's output
    reg [7:0] o_pri = 8'hFF;
    reg [1:0] o_ovpal = 2'd1, o_pfpal = 2'd0;
    reg       o_catt = 1'b0;
    always @(posedge clk)
        if (cc_en) begin
            if (in_map) begin
                o_pri   <= (c_ctl[1:0] == 2'd0) ? prio0 : (c_ctl[1:0] == 2'd1) ? prio1 :
                           (c_ctl[1:0] == 2'd2) ? prio2 : prio3;
                o_pfpal <= c_ctl[7:6];
                o_ovpal <= c_ctl[5:4];
                o_catt  <= c_ctl[3];
            end else begin
                o_pri <= d_mainpri; o_pfpal <= d_pfpal; o_ovpal <= d_ovpal; o_catt <= 1'b0;
            end
        end

    // ------------------------------------------------------------------ final color
    wire [8:0] lay  = sub[1] ? g_lay_r : g_lay_l;
    wire [7:0] gcol = sub[1] ? g_col_r : g_col_l;
    // layers for overlay priority and collisions: P0-P3, PF0, PF1, PF2/PF3 (and fifth player), BAK
    wire [7:0] pbits = {lay[8], lay[7] | lay[6], lay[5], lay[4], lay[3:0]};
    wire       ov_show = ov_opaque && |(o_pri & pbits);

    always @(posedge clk) begin
        pix       <= ov_show ? {o_ovpal, ov_c} : {o_pfpal, gcol};
        pix_blank <= g_blank;
        if (colclr)
            coldetect <= 8'h00;
        else if (!g_blank && ov_opaque && colmask[ov_c[7:5]])
            coldetect <= coldetect | {o_catt, pbits[6:0]};
    end
endmodule

`default_nettype wire
