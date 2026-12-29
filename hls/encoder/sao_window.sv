// Vitis may speculate reads even when the value is discarded. Filter the
// enable, keeping the one-cycle RAM return and HLS pipeline alignment.
module sao_window(
    input logic ap_clk,ap_rst,ap_start,
    output wire ap_done,ap_return,
    input logic [31:0] w,h,type_r,mask,
    output wire [12:0] src_address0,
    output wire src_ce0,
    input logic [7:0] src_q0,
    output wire [11:0] dst_address0,
    output wire dst_ce0,dst_we0,
    output wire [7:0] dst_d0,
    output wire [4:0] offsets_address0,
    output wire offsets_ce0,
    input logic [7:0] offsets_q0
);
    wire request;
    sao kernel(.src_ce0(request),.ap_idle(),.ap_ready(),.*);
    // With pitch 66, address = 64*hi + lo = 66*hi + (lo - 2*hi).
    // lo = (2*y + x) mod 64. For y,x <= 65 the folded value is
    // x - 66*k, k=floor((2*y+x)/64) in 0..3 (0..2 on the left).
    // Precompute the right boundary at start, before the first memory read.
    logic [8:0] right0, right1, right2, right3;
    logic [12:0] bottom;
    logic [7:0] available;
    always_ff @(posedge ap_clk) if (ap_start) begin
        right0 <= {2'b0,w[6:0]}+9'd1;
        right1 <= {2'b0,w[6:0]}-9'd65;
        right2 <= {2'b0,w[6:0]}-9'd131;
        right3 <= {2'b0,w[6:0]}-9'd197;
        bottom <= {h[6:0],6'b0}+{5'b0,h[6:0],1'b0}+13'd66;
        available <= mask[7:0];
    end
    wire [8:0] fold={3'b0,src_address0[5:0]}-{1'b0,src_address0[12:6],1'b0};
    wire left=fold==0 || fold==9'd446 || fold==9'd380;
    wire right=fold==right0 || fold==right1 || fold==right2 || fold==right3;
    wire top=src_address0<66;
    wire below=src_address0>=bottom;
    wire live = top ? (left ? available[4] : right ? available[5] : available[2]) :
                below ? (left ? available[6] : right ? available[7] : available[3]) :
                left ? available[0] : right ? available[1] : 1'b1;
    assign src_ce0=request && live;
endmodule
