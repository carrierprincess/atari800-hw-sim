// vbxe_blit.v - the blitter: runs the blitter list (BCBs of 21 bytes) from VRAM.
//
// It uses the SRAM's lowest-priority client, so it gets every slot the MEMAC window, the overlay,
// the XDL and the attribute map leave free, one access at a time.
//
// Per BCB (FX 1.26 manual): for each of height+1 source rows, repeated zoom-Y times, width+1
// source bytes are read (none when the AND mask is 0: the source is then the XOR mask), masked,
// and written zoom-X times to the destination, by mode:
//   0 copy (and 7, reserved)   1 copy if non-zero   2 add   3 or   4 and   5 xor
//   6 copy non-zero nibbles (for HR)
// Modes 1-6 skip a zero source byte without touching the destination, except mode 4, which writes
// zero. The destination steps by its X step per written byte and its Y step per written row; the
// source by its X step per byte and its Y step per source row. With the pattern bit, the source
// goes back to the start of its row after every PATTERN_WIDTH+1 bytes.
//
// Collisions (modes 1-6, where the destination is read): the first non-zero destination byte
// whose palette segment (bits 7-5) is enabled in the collision mask is latched as the collision
// code; in mode 6 each nibble is checked on its own (mask bit = nibble bits 3-1) and goes into its
// half of the code. The code is cleared when a BCB is loaded.
`default_nettype none

module vbxe_blit (
    input  wire        clk,
    input  wire        start,          // BLITTER_START with D0 = 1: run the list at bl_adr
    input  wire        stop,           // BLITTER_START with D0 = 0, or reset: stop at once
    input  wire [18:0] bl_adr,
    output reg  [7:0]  coll_code,
    output wire [1:0]  busy,           // {BUSY, BCB_LOAD}
    output reg         done,           // one clock at the end of the list (raises the IRQ)
    // VRAM
    output reg         b_req,
    output reg         b_we,
    output reg  [18:0] b_addr,
    output reg  [7:0]  b_wdata,
    input  wire        b_gnt,
    input  wire        b_ack,
    input  wire [7:0]  rdata
);
    localparam [3:0] S_IDLE = 4'd0, S_LOAD = 4'd1, S_ROW = 4'd2, S_SRC = 4'd3, S_BYTE = 4'd4,
                     S_DRD = 4'd5, S_DWR = 4'd6, S_NEXTB = 4'd7, S_ROWEND = 4'd8, S_SKIP = 4'd9,
                     S_ROWEND2 = 4'd10;
    reg [3:0]  st = S_IDLE;
    reg        wait_ack = 1'b0;

    // the BCB fields kept while it runs (the start addresses go to the row registers)
    reg [7:0]  b3, b4, b5, b9, b10, b11, b12, b13, b14, b15, b16, b17, b18, b19, b20;
    reg [4:0]  lidx = 5'd0;
    reg [18:0] lptr = 19'd0;

    wire [18:0] sstepy = {{6{b4[4]}}, b4[4:0], b3};
    wire [18:0] sstepx = {{11{b5[7]}}, b5};
    wire [18:0] dstepy = {{6{b10[4]}}, b10[4:0], b9};
    wire [18:0] dstepx = {{11{b11[7]}}, b11};
    wire [9:0]  width  = {1'b0, b13[0], b12} + 10'd1;
    wire [8:0]  height = {1'b0, b14} + 9'd1;
    wire [7:0]  andm   = b15;
    wire [7:0]  xorm   = b16;
    wire [7:0]  collm  = b17;
    wire [3:0]  zoomx  = {1'b0, b18[2:0]} + 4'd1;
    wire [3:0]  zoomy  = {1'b0, b18[6:4]} + 4'd1;
    wire        pat_on = b19[7];
    wire [6:0]  patw   = {1'b0, b19[5:0]} + 7'd1;
    wire        nextb  = b20[3];
    wire [2:0]  mode   = b20[2:0];
    wire        copy   = (mode == 3'd0) || (mode == 3'd7);

    // the operation
    reg [18:0] src_row, src_a, dst_row, dst_a;
    reg [9:0]  xleft;
    reg [8:0]  hleft;
    reg [3:0]  zx, zy;
    reg [6:0]  pat;
    reg [7:0]  c, wv;
    reg        rmw;
    reg [7:0]  act_mask;

    initial begin
        b3 = 0; b4 = 0; b5 = 0; b9 = 0; b10 = 0; b11 = 0; b12 = 0; b13 = 0; b14 = 0; b15 = 0;
        b16 = 0; b17 = 0; b18 = 0; b19 = 0; b20 = 0;
        coll_code = 8'h00; done = 1'b0; b_req = 1'b0; b_we = 1'b0; b_addr = 19'd0; b_wdata = 8'h00;
        src_row = 0; src_a = 0; dst_row = 0; dst_a = 0; xleft = 0; hleft = 0; zx = 0; zy = 0;
        pat = 0; c = 0; wv = 0; rmw = 0; act_mask = 0;
    end

    assign busy = {st != S_IDLE && st != S_LOAD, st == S_LOAD};

    // the request for the state we are in
    always @(*) begin
        b_req = 1'b0; b_we = 1'b0; b_addr = 19'd0; b_wdata = wv;
        if (!wait_ack)
            case (st)
                S_LOAD: begin b_req = 1'b1; b_addr = lptr; end
                S_SRC:  begin b_req = (andm != 8'h00); b_addr = src_a; end
                S_DRD:  begin b_req = 1'b1; b_addr = dst_a; end
                S_DWR:  begin b_req = 1'b1; b_we = 1'b1; b_addr = dst_a; end
                default: ;
            endcase
    end

    // the value written for source c over destination d, and the collision code after it
    function [7:0] op(input [2:0] m, input [7:0] s, input [7:0] d);
        case (m)
            3'd2: op = s + d;
            3'd3: op = s | d;
            3'd4: op = s & d;
            3'd5: op = s ^ d;
            3'd6: op = {(s[7:4] != 4'h0) ? s[7:4] : d[7:4], (s[3:0] != 4'h0) ? s[3:0] : d[3:0]};
            default: op = s;
        endcase
    endfunction

    // One address adder, shared: every state that moves an address moves only one.
    reg  [18:0] add_a, add_b;
    always @(*) begin
        case (st)
            S_LOAD:          begin add_a = lptr;    add_b = 19'd1;  end
            S_NEXTB:         begin add_a = src_a;   add_b = sstepx; end
            S_ROWEND:        begin add_a = dst_row; add_b = dstepy; end
            S_ROWEND2:       begin add_a = src_row; add_b = sstepy; end
            default:         begin add_a = dst_a;   add_b = dstepx; end     // S_DWR, S_SKIP
        endcase
    end
    wire [18:0] sum = add_a + add_b;

    always @(posedge clk) begin
        done <= 1'b0;
        if (b_gnt) wait_ack <= 1'b1;
        if (b_ack) wait_ack <= 1'b0;
        if (stop) begin
            st <= S_IDLE; wait_ack <= 1'b0;
        end else if (start) begin
            st <= S_LOAD; lptr <= bl_adr; lidx <= 5'd0; wait_ack <= 1'b0;
        end else case (st)
            S_LOAD:
                if (b_ack) begin
                    // the start addresses go straight to the row registers
                    case (lidx)
                        5'd0: src_row[7:0]   <= rdata;
                        5'd1: src_row[15:8]  <= rdata;
                        5'd2: src_row[18:16] <= rdata[2:0];
                        5'd6: dst_row[7:0]   <= rdata;
                        5'd7: dst_row[15:8]  <= rdata;
                        5'd8: dst_row[18:16] <= rdata[2:0];
                        5'd3: b3 <= rdata;   5'd4: b4 <= rdata;   5'd5: b5 <= rdata;
                        5'd9: b9 <= rdata;   5'd10: b10 <= rdata; 5'd11: b11 <= rdata;
                        5'd12: b12 <= rdata; 5'd13: b13 <= rdata; 5'd14: b14 <= rdata;
                        5'd15: b15 <= rdata; 5'd16: b16 <= rdata; 5'd17: b17 <= rdata;
                        5'd18: b18 <= rdata; 5'd19: b19 <= rdata; 5'd20: b20 <= rdata;
                        default: ;
                    endcase
                    lptr <= sum;
                    if (lidx == 5'd20) begin
                        lidx <= 5'd0;
                        st   <= S_ROW;
                        hleft <= 9'd0;      // set from the BCB in S_ROW
                        zy   <= 4'd0;
                        coll_code <= 8'h00;
                    end else
                        lidx <= lidx + 5'd1;
                end
            S_ROW: begin
                if (hleft == 9'd0) begin    // first row of the BCB
                    hleft <= height; act_mask <= collm;
                end
                src_a <= src_row; dst_a <= dst_row;
                xleft <= width;
                pat   <= patw;
                st    <= S_SRC;
            end
            S_SRC:
                if (andm == 8'h00) begin
                    c <= xorm; st <= S_BYTE;
                end else if (b_ack) begin
                    c <= (rdata & andm) ^ xorm; st <= S_BYTE;
                end
            S_BYTE: begin
                zx <= 4'd0;
                if (copy) begin
                    rmw <= 1'b0; wv <= c; st <= S_DWR;
                end else if (c == 8'h00) begin
                    if (mode == 3'd4) begin rmw <= 1'b0; wv <= 8'h00; st <= S_DWR; end
                    else st <= S_SKIP;
                end else if (mode == 3'd1 && collm == 8'h00) begin
                    rmw <= 1'b0; wv <= c; st <= S_DWR;
                end else begin
                    rmw <= 1'b1; st <= S_DRD;
                end
            end
            S_DRD:
                if (b_ack) begin
                    wv <= op(mode, c, rdata);
                    if (mode == 3'd6) begin
                        if (c[3:0] != 4'h0 && rdata[3:0] != 4'h0 && act_mask[rdata[3:1]]) begin
                            coll_code[3:0] <= rdata[3:0]; act_mask <= 8'h00;
                        end
                        // the low nibble first: a hit there disarms the mask for the high one
                        if (c[7:4] != 4'h0 && rdata[7:4] != 4'h0 && act_mask[rdata[7:5]] &&
                            !(c[3:0] != 4'h0 && rdata[3:0] != 4'h0 && act_mask[rdata[3:1]])) begin
                            coll_code[7:4] <= rdata[7:4]; act_mask <= 8'h00;
                        end
                    end else if (rdata != 8'h00 && act_mask[rdata[7:5]]) begin
                        coll_code <= rdata; act_mask <= 8'h00;
                    end
                    st <= S_DWR;
                end
            S_DWR:
                if (b_ack) begin
                    dst_a <= sum;
                    if (zx + 4'd1 == zoomx) st <= S_NEXTB;
                    else begin zx <= zx + 4'd1; st <= rmw ? S_DRD : S_DWR; end
                end
            S_SKIP: begin                   // a zero source byte: step over its destination bytes
                dst_a <= sum;
                if (zx + 4'd1 == zoomx) st <= S_NEXTB;
                else zx <= zx + 4'd1;
            end
            S_NEXTB: begin
                if (pat_on && pat == 7'd1) begin
                    src_a <= src_row; pat <= patw;
                end else begin
                    src_a <= sum; pat <= pat - 7'd1;
                end
                if (xleft == 10'd1) st <= S_ROWEND;
                else begin xleft <= xleft - 10'd1; st <= S_SRC; end
            end
            S_ROWEND: begin
                dst_row <= sum;
                if (zy + 4'd1 == zoomy) begin
                    zy <= 4'd0;
                    st <= S_ROWEND2;
                end else begin
                    zy <= zy + 4'd1; st <= S_ROW;
                end
            end
            S_ROWEND2: begin
                src_row <= sum;
                begin
                    if (hleft == 9'd1) begin
                        if (nextb) st <= S_LOAD;
                        else begin st <= S_IDLE; done <= 1'b1; end
                    end else begin
                        hleft <= hleft - 9'd1; st <= S_ROW;
                    end
                end
            end
            default: ;
        endcase
    end
endmodule

`default_nettype wire
