// Main All-Intra: ordered syntax/levels to byte-aligned CABAC RBSP.
module cabac_tile_top #(parameter bit BUFFER_IO = 0) (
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
    wire [63:0] cmd;
    wire cmd_valid, cmd_ready, byte_valid, byte_last, byte_ready;
    wire [7:0] byte_data;

    // Optional registered Tile boundary. Each stage holds its entire payload
    // under backpressure and can replace a word on the same edge it drains.
    if (BUFFER_IO) begin : buffered
        logic [63:0] in_q;
        logic [8:0] out_q;
        logic full_in, full_out;
        assign s_axis_tready = rst_n && (!full_in || cmd_ready);
        assign byte_ready = rst_n && (!full_out || m_axis_tready);
        assign cmd = in_q;
        assign cmd_valid = full_in;
        assign m_axis_tvalid = full_out;
        assign {m_axis_tlast,m_axis_tdata} = out_q;
        always_ff @(posedge clk) begin
            if (!rst_n) begin
                full_in <= 0;
                full_out <= 0;
            end else begin
                if (s_axis_tready) begin
                    full_in <= s_axis_tvalid;
                    in_q <= s_axis_tdata;
                end
                if (byte_ready) begin
                    full_out <= byte_valid;
                    out_q <= {byte_last,byte_data};
                end
            end
        end
    end else begin : direct
        assign cmd = s_axis_tdata;
        assign cmd_valid = s_axis_tvalid;
        assign s_axis_tready = cmd_ready;
        assign m_axis_tdata = byte_data;
        assign m_axis_tlast = byte_last;
        assign m_axis_tvalid = byte_valid;
        assign byte_ready = m_axis_tready;
    end

    assign protocol_error = node_error || coeff_error || syntax_error || bin_error;

    cabac_ctu ctu (
        .clk, .rst_n,
        .s_axis_tdata(cmd), .s_axis_tvalid(cmd_valid), .s_axis_tready(cmd_ready),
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
        .m_axis_tdata(byte_data), .m_axis_tvalid(byte_valid), .m_axis_tready(byte_ready),
        .m_axis_tlast(byte_last), .protocol_error(bin_error)
    );
endmodule
