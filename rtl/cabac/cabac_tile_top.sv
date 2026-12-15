// Main All-Intra: ordered syntax/levels to byte-aligned CABAC RBSP.
module cabac_tile_top (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [63:0] s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    output logic [7:0]  m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        m_axis_tlast,
    output logic        protocol_error
);
    // Each stage forwards data and valid. Ready travels upstream.
    logic [63:0] node_data, coeff_data, syntax_data;
    logic node_valid, node_ready, node_error;
    logic coeff_valid, coeff_ready, coeff_error;
    logic syntax_valid, syntax_ready, syntax_error;
    logic bin_error;

    assign protocol_error = node_error || coeff_error || syntax_error || bin_error;

    cabac_ctu ctu (
        .clk, .rst_n,
        .s_axis_tdata, .s_axis_tvalid, .s_axis_tready,
        .m_axis_tdata(node_data), .m_axis_tvalid(node_valid), .m_axis_tready(node_ready),
        .protocol_error(node_error)
    );

    cabac_coeff coeff (
        .clk, .rst_n,
        .s_axis_tdata(node_data), .s_axis_tvalid(node_valid), .s_axis_tready(node_ready),
        .m_axis_tdata(coeff_data), .m_axis_tvalid(coeff_valid), .m_axis_tready(coeff_ready),
        .protocol_error(coeff_error)
    );

    cabac_syntax syntax (
        .clk, .rst_n,
        .s_axis_tdata(coeff_data), .s_axis_tvalid(coeff_valid), .s_axis_tready(coeff_ready),
        .m_axis_tdata(syntax_data), .m_axis_tvalid(syntax_valid), .m_axis_tready(syntax_ready),
        .protocol_error(syntax_error)
    );

    cabac_bins emitter (
        .clk, .rst_n,
        .s_axis_tdata(syntax_data), .s_axis_tvalid(syntax_valid), .s_axis_tready(syntax_ready),
        .m_axis_tdata, .m_axis_tvalid, .m_axis_tready, .m_axis_tlast, .protocol_error(bin_error)
    );
endmodule
