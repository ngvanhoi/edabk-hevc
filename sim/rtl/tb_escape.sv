`timescale 1ns/1ps
module tb_escape;
    logic clk = 0, rst_n = 0;
    always #5 clk = !clk;
    `include "ready_pattern.svh"

    logic [7:0] input_data, output_data;
    logic input_valid = 0, input_ready, input_last, output_valid, output_last;
    logic [31:0] pad_words;
    logic stalled = 0;
    logic [8:0] stalled_word;
    int expected_fd, plans = 0, packets = 0, bytes = 0;

    hevc_rbsp_escape dut (
        .clk, .rst_n, .pad_words,
        .s_axis_tdata(input_data), .s_axis_tvalid(input_valid), .s_axis_tready(input_ready), .s_axis_tlast(input_last),
        .m_axis_tdata(output_data), .m_axis_tvalid(output_valid), .m_axis_tready(ready_pattern), .m_axis_tlast(output_last)
    );

    always @(posedge clk) if (rst_n) begin
        int expected;
        if (stalled && (!output_valid || {output_last, output_data} !== stalled_word))
            $fatal(1, "RBSP escape changed output under backpressure");
        stalled = output_valid && !ready_pattern;
        stalled_word = {output_last, output_data};
        if (output_valid && ready_pattern) begin
            if ($fscanf(expected_fd, "%h", expected) != 1 || {output_last, output_data} !== expected[8:0])
                $fatal(1, "RBSP escape mismatch at byte %0d", bytes);
            if (output_last) packets++;
            bytes++;
        end
    end

    initial begin
        int input_fd, value, last, pad;
        input_fd = $fopen("escape.input", "r");
        expected_fd = $fopen("escape.bytes", "r");
        if (input_fd == 0 || expected_fd == 0) $fatal(1, "Missing escape vectors");
        repeat (3) @(negedge clk);
        rst_n = 1;
        while ($fscanf(input_fd, "%h %h %h", value, last, pad) == 3) begin
            @(negedge clk);
            input_valid = 1;
            input_data = value[7:0];
            input_last = last[0];
            pad_words = pad;
            plans += last;
            do @(posedge clk); while (!input_ready);
        end
        @(negedge clk);
        input_valid = 0;
        wait (packets == plans);
        repeat (8) @(negedge clk);
        if ($fscanf(expected_fd, "%h", value) == 1 || packets == 0) $fatal(1, "Missing escape output");
        $display("PASS ESCAPE packets=%0d bytes=%0d seed=%0d", packets, bytes, seed);
        $finish;
    end

    initial begin
        #10000000;
        $fatal(1, "Escape test timed out");
    end
endmodule
