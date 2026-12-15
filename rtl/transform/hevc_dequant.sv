// Inverse quantization for Main 8-bit with flat scaling lists.
module hevc_dequant (
    input  logic               clk,
    input  logic               rst_n,
    input  logic        [2:0]  s_log2_size,
    input  logic        [5:0]  s_effective_qp,
    input  logic signed [15:0] s_axis_tdata,
    input  logic               s_axis_tvalid,
    output logic               s_axis_tready,
    input  logic               s_axis_tlast,
    output logic signed [15:0] m_axis_tdata,
    output logic               m_axis_tvalid,
    input  logic               m_axis_tready,
    output logic               m_axis_tlast
);
    logic signed [5:0] shift, shift_q;
    logic [3:0] qp_div6;
    logic [2:0] qp_mod6;
    logic signed [7:0] scale;
    logic signed [31:0] product_q, scaled;
    logic signed [15:0] clipped;
    logic product_valid, product_last;
    logic output_ready;
    assign output_ready = !m_axis_tvalid || m_axis_tready;
    assign s_axis_tready = rst_n && (!product_valid || output_ready);

    always_comb begin
        qp_div6 = 4'(s_effective_qp / 6'd6);
        qp_mod6 = 3'(s_effective_qp % 6'd6);
        case (qp_mod6)
            0: scale = 40;
            1: scale = 45;
            2: scale = 51;
            3: scale = 57;
            4: scale = 64;
            default: scale = 72;
        endcase
        // IQUANT_SHIFT - (15 - 8 - log2(N) + QP/6).
        shift = $signed({3'b0, s_log2_size}) - 6'sd1 - $signed({2'b0, qp_div6});
    end

    // Stage 1 captures shift and product together, even on back-to-back QP changes.
    always_ff @(posedge clk) begin
        if (!rst_n) product_valid <= 0;
        else if (s_axis_tready) begin
            product_valid <= s_axis_tvalid;
            if (s_axis_tvalid) begin
                product_q <= s_axis_tdata * scale;
                shift_q <= shift;
                product_last <= s_axis_tlast;
            end
        end
    end

    // Stage 2 rounds only on a right shift, then saturates to signed 16 bits.
    always_comb begin
        if (shift_q > 0)
            scaled = (product_q + (32'sd1 <<< (shift_q - 1'b1))) >>> shift_q;
        else
            scaled = product_q <<< -shift_q;

        if (scaled > 32767) clipped = 16'sh7fff;
        else if (scaled < -32768) clipped = 16'sh8000;
        else clipped = scaled[15:0];
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            m_axis_tvalid <= 0;
            m_axis_tlast <= 0;
            m_axis_tdata <= 0;
        end else if (output_ready) begin
            m_axis_tvalid <= product_valid;
            if (product_valid) begin
                m_axis_tlast <= product_last;
                m_axis_tdata <= clipped;
            end
        end
    end
endmodule
