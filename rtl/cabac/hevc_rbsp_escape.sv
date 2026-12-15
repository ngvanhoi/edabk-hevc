// Apply emulation prevention across one complete RBSP, including its header.
// The producer supplies the count of cabac_zero_word triplets with TLAST.
module hevc_rbsp_escape (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [7:0]  s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    input  logic        s_axis_tlast,
    input  logic [31:0] pad_words,
    output logic [7:0]  m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        m_axis_tlast
);
    typedef enum logic [1:0] { BODY, TRAILING_ESCAPE, PADDING } state_t;
    state_t state;
    logic [1:0] zero_count, pad_index;
    logic [31:0] pad_remaining;
    logic insert_escape, last_byte;
    assign insert_escape = zero_count == 2 && s_axis_tdata <= 3;

    assign s_axis_tready = rst_n && state == BODY && m_axis_tready && !insert_escape;
    assign m_axis_tvalid = rst_n && (state != BODY || s_axis_tvalid);

    // Hold the input byte while emitting 0x03. Each padding word
    // emits the three bytes 00 00 03, with TLAST on the final 03.
    always_comb begin
        case (state)
            PADDING: begin
                m_axis_tdata = pad_index == 2 ? 8'd3 : 8'd0;
                last_byte = pad_index == 2 && pad_remaining == 1;
            end
            TRAILING_ESCAPE: begin
                m_axis_tdata = 8'd3;
                last_byte = pad_remaining == 0;
            end
            default: begin
                m_axis_tdata = insert_escape ? 8'd3 : s_axis_tdata;
                last_byte = state == BODY && !insert_escape && s_axis_tlast &&
                            s_axis_tdata != 0 && pad_words == 0;
            end
        endcase
    end
    assign m_axis_tlast = m_axis_tvalid && last_byte;

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= BODY;
            zero_count <= 0;
            pad_index <= 0;
            pad_remaining <= 0;
        end else if (m_axis_tvalid && m_axis_tready) begin
            case (state)
                BODY: begin
                    if (insert_escape) zero_count <= 0;
                    else if (s_axis_tlast) begin
                        zero_count <= 0;
                        pad_remaining <= pad_words;
                        if (s_axis_tdata == 0) state <= TRAILING_ESCAPE;
                        else if (pad_words != 0) state <= PADDING;
                    end else zero_count <= s_axis_tdata == 0 ? zero_count + 1'b1 : 2'd0;
                end
                TRAILING_ESCAPE: state <= pad_remaining == 0 ? BODY : PADDING;
                PADDING: begin
                    if (pad_index == 2) begin
                        pad_index <= 0;
                        pad_remaining <= pad_remaining - 1'b1;
                        if (pad_remaining == 1) state <= BODY;
                    end else pad_index <= pad_index + 1'b1;
                end
                default: state <= BODY;
            endcase
        end
    end
endmodule
