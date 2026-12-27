// One Main 8-bit TU at a time. Outputs are independent streams in raster order.
// Each quantized level goes both to the mode decision buffer and to dequant.
module hevc_tq_top #(parameter bit WIDE = 0) (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               cfg_valid,
    output logic               cfg_ready,
    input  logic        [2:0]  cfg_log2_size,
    input  logic               cfg_dst,
    input  logic               cfg_skip,
    input  logic               cfg_rotate,
    input  logic        [1:0]  cfg_component,
    input  logic        [1:0]  cfg_scan,
    input  logic        [5:0]  cfg_qp,
    input  logic        [5:0]  cfg_effective_qp,
    input  logic        [2:0]  cfg_cbf_context,
    input  logic               cfg_sign_hiding,
    input  logic signed [15:0] s_axis_tdata,
    input  logic               s_axis_tvalid,
    input  logic               s_axis_tlast,
    output logic               s_axis_tready,
    output logic signed [15:0] m_level_tdata,
    output logic               m_level_tvalid,
    output logic               m_level_tlast,
    input  logic               m_level_tready,
    output logic signed [15:0] m_residual_tdata,
    output logic               m_residual_tvalid,
    output logic               m_residual_tlast,
    input  logic               m_residual_tready,
    output logic        [31:0] abs_sum,
    output logic               protocol_error
);
    logic [2:0] log_size;
    logic [5:0] effective_qp;
    logic fwd_cfg_ready, inv_cfg_ready, quant_cfg_ready;
    logic fwd_error, inv_error, quant_error, cfg_error;
    logic fwd_valid, fwd_last, fwd_ready;
    logic quant_valid, quant_last, quant_ready;
    logic dq_valid, dq_ready, dq_last, dq_input_ready, dq_pending;
    logic signed [15:0] fwd_data, quant_data, dq_data;
    logic invalid_config, start;

    assign invalid_config = cfg_log2_size < 2 || cfg_log2_size > 5 || cfg_component > 2 ||
                            cfg_scan > 2 || cfg_qp > 51 || cfg_effective_qp > 51 ||
                            cfg_cbf_context > 4 || (cfg_rotate && !cfg_skip) ||
                            (cfg_dst && (cfg_log2_size != 2 || cfg_skip || cfg_component != 0));
    assign protocol_error = cfg_error || fwd_error || inv_error || quant_error;
    assign cfg_ready = fwd_cfg_ready && inv_cfg_ready && quant_cfg_ready &&
                       !m_level_tvalid && !dq_pending && !protocol_error;
    assign start = cfg_ready && cfg_valid && !invalid_config;

    // All three stages start together. Dequant needs these settings later
    // when the quantized levels reach the shared output buffer.
    always_ff @(posedge clk) begin
        if (!rst_n) cfg_error <= 0;
        else if (cfg_valid && cfg_ready) begin
            if (invalid_config) cfg_error <= 1;
            else begin
                log_size <= cfg_log2_size;
                effective_qp <= cfg_effective_qp;
            end
        end
    end

    hevc_transform #(.WIDE(WIDE)) forward_path (
        .clk, .rst_n, .cfg_valid(start), .cfg_ready(fwd_cfg_ready), .cfg_inverse(1'b0),
        .cfg_log2_size, .cfg_dst, .cfg_skip, .cfg_rotate,
        .s_axis_tdata, .s_axis_tvalid, .s_axis_tready, .s_axis_tlast,
        .m_axis_tdata(fwd_data), .m_axis_tvalid(fwd_valid), .m_axis_tready(fwd_ready),
        .m_axis_tlast(fwd_last), .protocol_error(fwd_error)
    );

    hevc_quant_rdoq quant (
        .clk, .rst_n, .cfg_valid(start), .cfg_ready(quant_cfg_ready), .cfg_log2_size,
        .cfg_component, .cfg_scan, .cfg_qp, .cfg_effective_qp, .cfg_cbf_context, .cfg_sign_hiding,
        .s_axis_tdata({{16{fwd_data[15]}}, fwd_data}), .s_axis_tvalid(fwd_valid),
        .s_axis_tready(fwd_ready), .s_axis_tlast(fwd_last),
        .m_axis_tdata(quant_data), .m_axis_tvalid(quant_valid), .m_axis_tready(quant_ready),
        .m_axis_tlast(quant_last), .abs_sum, .protocol_error(quant_error)
    );

    // Each consumer clears only its own pending bit. A stalled consumer holds
    // the shared payload stable even if the other one has already consumed it.
    assign quant_ready = (!m_level_tvalid || m_level_tready) && (!dq_pending || dq_input_ready);

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            m_level_tvalid <= 0;
            dq_pending <= 0;
        end else if (quant_valid && quant_ready) begin
            // Refill on the same edge that consumes the previous level.
            m_level_tdata <= quant_data;
            m_level_tlast <= quant_last;
            m_level_tvalid <= 1;
            dq_pending <= 1;
        end else begin
            if (m_level_tready) m_level_tvalid <= 0;
            if (dq_input_ready) dq_pending <= 0;
        end
    end

    hevc_dequant dequant (
        .clk, .rst_n, .s_log2_size(log_size), .s_effective_qp(effective_qp),
        .s_axis_tdata(m_level_tdata), .s_axis_tvalid(dq_pending), .s_axis_tready(dq_input_ready),
        .s_axis_tlast(m_level_tlast), .m_axis_tdata(dq_data), .m_axis_tvalid(dq_valid),
        .m_axis_tready(dq_ready), .m_axis_tlast(dq_last)
    );

    hevc_transform #(.WIDE(WIDE)) inverse_path (
        .clk, .rst_n, .cfg_valid(start), .cfg_ready(inv_cfg_ready), .cfg_inverse(1'b1),
        .cfg_log2_size, .cfg_dst, .cfg_skip, .cfg_rotate,
        .s_axis_tdata(dq_data), .s_axis_tvalid(dq_valid), .s_axis_tready(dq_ready), .s_axis_tlast(dq_last),
        .m_axis_tdata(m_residual_tdata), .m_axis_tvalid(m_residual_tvalid),
        .m_axis_tready(m_residual_tready), .m_axis_tlast(m_residual_tlast), .protocol_error(inv_error)
    );
endmodule
