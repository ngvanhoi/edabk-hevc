// Timing fixture only. Launch and capture all DUT ports with same-clock
// flip-flops, including ready, so that STA includes both sides of the DUT.
// These pins are independent stimuli/observations, not an AXI register slice.
module cabac_timing_probe (
    input  logic        clk,
    input  logic [66:0] drive,
    output logic [11:0] observe
);
    logic [66:0] source;
    logic rst_n, input_valid, input_ready;
    logic output_valid, output_ready, output_last, protocol_error;
    logic [63:0] input_data;
    logic [7:0] output_data;

    assign {rst_n, output_ready, input_valid, input_data} = source;
    always_ff @(posedge clk) begin
        source <= drive;
        observe <= {protocol_error, output_last, output_valid, input_ready, output_data};
    end

    cabac_tile_top dut (
        .clk, .rst_n,
        .s_axis_tdata(input_data), .s_axis_tvalid(input_valid), .s_axis_tready(input_ready),
        .m_axis_tdata(output_data), .m_axis_tvalid(output_valid), .m_axis_tready(output_ready),
        .m_axis_tlast(output_last), .protocol_error
    );
endmodule
