// Expand Main-profile syntax elements into the primitive tokens of cabac_tile_top.
module cabac_syntax (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [63:0] s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    output logic [63:0] m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        protocol_error
);
    localparam logic [3:0] EP_BITS = 1, CTX_GROUP = 2, COEFF_REMAIN = 4, SAO_TYPE = 5;
    typedef enum logic [2:0] { RECEIVE, RESOLVE_RICE, SEND_PREFIX, SEND_SUFFIX,
                               SEND_SAO_CTX, SEND_SAO_EP } state_t;
    state_t state;
    logic [15:0] remainder;
    logic [4:0] prefix_length, suffix_length;
    logic [1:0] sao_type;
    logic [15:0] limit, symbol, divisor;
    logic [2:0] rice;
    logic [31:0] prefix_word;
    logic [3:0] kind;
    assign kind = s_axis_tdata[63:60];

    // Opcodes 0..3 pass straight through. The other commands own the
    // output until their last token is accepted.
    logic passthrough;
    assign passthrough = kind < COEFF_REMAIN;
    assign s_axis_tready = rst_n && state == RECEIVE && (!passthrough || m_axis_tready);
    assign m_axis_tvalid = rst_n && (state == RECEIVE ? s_axis_tvalid && passthrough
                                                      : state != RESOLVE_RICE);
    assign rice = s_axis_tdata[34:32];
    assign symbol = s_axis_tdata[15:0];
    assign limit = 16'd3 << rice;
    assign divisor = 16'd1 << suffix_length;
    assign prefix_word = (32'd1 << prefix_length) - 32'd2;

    always_comb begin
        case (state)
            SEND_PREFIX: m_axis_tdata = {EP_BITS, 23'b0, prefix_length, prefix_word};
            SEND_SUFFIX: m_axis_tdata = {EP_BITS, 23'b0, suffix_length, 16'b0, remainder};
            SEND_SAO_CTX: m_axis_tdata = {CTX_GROUP, 46'b0, 5'd23, (sao_type != 0), 8'b0};
            SEND_SAO_EP: m_axis_tdata = {EP_BITS, 22'b0, 6'd1, 31'b0, (sao_type == 2)};
            default: m_axis_tdata = s_axis_tdata;
        endcase
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= RECEIVE;
            remainder <= 0;
            prefix_length <= 0;
            suffix_length <= 0;
            sao_type <= 0;
            protocol_error <= 0;
        end else begin
            case (state)
                RECEIVE: if (s_axis_tvalid && s_axis_tready && !passthrough) begin
                    if (kind == COEFF_REMAIN && rice <= 4 && !symbol[15]) begin
                        suffix_length <= {2'b0, rice};
                        if (symbol < limit) begin
                            prefix_length <= 5'(symbol >> rice) + 5'd1;
                            remainder <= symbol & ((16'd1 << rice) - 1'b1);
                            state <= SEND_PREFIX;
                        end else begin
                            prefix_length <= 5'd4;
                            remainder <= symbol - limit;
                            state <= RESOLVE_RICE;
                        end
                    end else if (kind == SAO_TYPE && s_axis_tdata[1:0] <= 2) begin
                        sao_type <= s_axis_tdata[1:0];
                        state <= SEND_SAO_CTX;
                    end else protocol_error <= 1;
                end
                RESOLVE_RICE: begin
                    if (remainder < divisor) state <= SEND_PREFIX;
                    else begin
                        remainder <= remainder - divisor;
                        suffix_length <= suffix_length + 1'b1;
                        prefix_length <= prefix_length + 1'b1;
                    end
                end
                SEND_PREFIX: if (m_axis_tready) state <= suffix_length != 0 ? SEND_SUFFIX : RECEIVE;
                SEND_SAO_CTX: if (m_axis_tready) state <= sao_type != 0 ? SEND_SAO_EP : RECEIVE;
                default: if (m_axis_tready) state <= RECEIVE;
            endcase
        end
    end
endmodule
