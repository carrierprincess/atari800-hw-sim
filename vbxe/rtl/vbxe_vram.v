// vbxe_vram.v - the 512 KB SRAM (U4) and who uses it.
//
// The SRAM is asynchronous with a single data bus, so the core gives it one access per clk14:
// eight per machine cycle. A client presents a request during one clock; if it is granted that
// clock (gnt), the SRAM is driven during the next clock, and read data comes back with ack during
// the clock after that. Fixed priority, highest first:
//
//   m  MEMAC: the CPU or ANTIC reading or writing VRAM through a window. It only asks in ph 6 (see
//      vbxe_bus), so it only ever uses the SRAM in ph 7.
//   v  the overlay. It asks in odd ph, so it uses the even slots (0, 2, 4, 6); it never meets MEMAC.
//   x  the XDL and attribute map readers.
//   b  the blitter (lowest; takes whatever is left).
//
// Writes hold /WE low for the whole access clock with the address set at the same edge. That is
// fine for the simulation model; on the board the /WE pulse may need to be narrowed within the
// clock to meet the SRAM's address set-up time (not checked yet).
`default_nettype none

module vbxe_vram (
    input  wire        clk,
    // MEMAC
    input  wire        m_req,
    input  wire        m_we,
    input  wire [18:0] m_addr,
    input  wire [7:0]  m_wdata,
    output reg  [7:0]  m_rdata,
    output reg         m_ack,
    // overlay (reads)
    input  wire        v_req,
    input  wire [18:0] v_addr,
    output wire        v_gnt,
    output reg         v_ack,
    // XDL / attribute map (reads)
    input  wire        x_req,
    input  wire [18:0] x_addr,
    output wire        x_gnt,
    output reg         x_ack,
    // blitter
    input  wire        b_req,
    input  wire        b_we,
    input  wire [18:0] b_addr,
    input  wire [7:0]  b_wdata,
    output wire        b_gnt,
    output reg         b_ack,
    // read data for v, x and b (valid with their ack)
    output reg  [7:0]  rdata,
    // SRAM pins
    output reg  [18:0] ra,
    input  wire [7:0]  rd_in,
    output reg  [7:0]  rd_out,
    output reg         rd_oe,
    output reg         roe_n,
    output reg         rwe_n,
    output reg         rcs_n
);
    wire m_gnt = m_req;
    assign v_gnt = v_req & ~m_req;
    assign x_gnt = x_req & ~m_req & ~v_req;
    assign b_gnt = b_req & ~m_req & ~v_req & ~x_req;

    reg [1:0] who;          // client of the access now on the SRAM: 0 m, 1 v, 2 x, 3 b
    reg       rd_busy;      // the access now on the SRAM is a read

    initial begin
        rcs_n = 1'b1; roe_n = 1'b1; rwe_n = 1'b1; rd_oe = 1'b0; rd_busy = 1'b0;
        m_ack = 1'b0; v_ack = 1'b0; x_ack = 1'b0; b_ack = 1'b0; who = 2'd0;
        ra = 19'd0; rd_out = 8'd0; rdata = 8'd0; m_rdata = 8'd0;
    end

    always @(posedge clk) begin
        // the access that was on the SRAM during this clock completes
        m_ack <= 1'b0; v_ack <= 1'b0; x_ack <= 1'b0; b_ack <= 1'b0;
        if (rd_busy) begin
            if (who == 2'd0) m_rdata <= rd_in; else rdata <= rd_in;
            case (who)
                2'd0: m_ack <= 1'b1;
                2'd1: v_ack <= 1'b1;
                2'd2: x_ack <= 1'b1;
                default: b_ack <= 1'b1;
            endcase
        end
        // the next access
        rd_busy <= 1'b0;
        rcs_n <= 1'b1; roe_n <= 1'b1; rwe_n <= 1'b1; rd_oe <= 1'b0;
        if (m_gnt) begin
            ra <= m_addr; rcs_n <= 1'b0; who <= 2'd0;
            if (m_we) begin
                rwe_n <= 1'b0; rd_out <= m_wdata; rd_oe <= 1'b1;
                m_ack <= 1'b1;
            end else begin
                roe_n <= 1'b0; rd_busy <= 1'b1;
            end
        end else if (v_gnt) begin
            ra <= v_addr; rcs_n <= 1'b0; roe_n <= 1'b0; rd_busy <= 1'b1; who <= 2'd1;
        end else if (x_gnt) begin
            ra <= x_addr; rcs_n <= 1'b0; roe_n <= 1'b0; rd_busy <= 1'b1; who <= 2'd2;
        end else if (b_gnt) begin
            ra <= b_addr; rcs_n <= 1'b0; who <= 2'd3;
            if (b_we) begin
                rwe_n <= 1'b0; rd_out <= b_wdata; rd_oe <= 1'b1;
                b_ack <= 1'b1;
            end else begin
                roe_n <= 1'b0; rd_busy <= 1'b1;
            end
        end
    end
endmodule

`default_nettype wire
