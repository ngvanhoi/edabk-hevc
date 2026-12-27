`timescale 1ns/1ps
module tb_transform #(parameter bit WIDE = 0);
    logic clk = 0, rst_n = 0;
    always #5 clk = !clk;
    `include "ready_pattern.svh"

    logic cfg_valid = 0, cfg_ready;
    int log2_size, inverse, dst, skip, rotate, effective_qp;
    logic signed [15:0] input_sample;
    logic input_valid = 0, input_last = 0, tf_ready, dq_ready;
    logic [15:0] tf_data, dq_data;
    logic tf_valid, tf_last, dq_valid, dq_last, protocol_error;
    logic check_dequant = 0;
    logic valid, last, stalled = 0;
    logic [15:0] result;
    logic [16:0] stalled_word;
    logic [15:0] inputs [0:1023], expected [0:1023];
    logic [15:0] burst_in [0:831], burst_out [0:831];
    logic [51:0] captured = 0;
    logic burst = 0;
    int count = 0, received = 0;
    int transform_cases = 0, dequant_cases = 0;
    longint transform_samples = 0, dequant_samples = 0;
    int first_output, last_input, previous_config [2:5], period [2:5], latency [2:5];

    hevc_transform #(.WIDE(WIDE)) transform (
        .clk, .rst_n, .cfg_valid, .cfg_ready,
        .cfg_log2_size(log2_size[2:0]), .cfg_inverse(inverse[0]), .cfg_dst(dst[0]),
        .cfg_skip(skip[0]), .cfg_rotate(rotate[0]),
        .s_axis_tdata(input_sample), .s_axis_tvalid(input_valid && !check_dequant),
        .s_axis_tready(tf_ready), .s_axis_tlast(input_last),
        .m_axis_tdata(tf_data), .m_axis_tvalid(tf_valid), .m_axis_tready(ready_pattern),
        .m_axis_tlast(tf_last), .protocol_error
    );
    hevc_dequant dequant (
        .clk, .rst_n, .s_log2_size(log2_size[2:0]), .s_effective_qp(effective_qp[5:0]),
        .s_axis_tdata(input_sample), .s_axis_tvalid(input_valid && check_dequant),
        .s_axis_tready(dq_ready), .s_axis_tlast(input_last),
        .m_axis_tdata(dq_data), .m_axis_tvalid(dq_valid), .m_axis_tready(ready_pattern), .m_axis_tlast(dq_last)
    );
    assign valid = check_dequant ? dq_valid : tf_valid;
    assign last = check_dequant ? dq_last : tf_last;
    assign result = check_dequant ? dq_data : tf_data;

    always @(posedge clk) if (rst_n) begin
        if (protocol_error) $fatal(1, "Transform protocol error");
        if (received>0 && received<count && !valid)
            $fatal(1, "Bubble inside Transform/Dequant output burst");
        if (stalled && (!valid || {last, result} !== stalled_word))
            $fatal(1, "Transform or dequant changed output under backpressure");
        stalled = valid && !ready_pattern;
        stalled_word = {last, result};
        if (valid && ready_pattern) begin
            if (received >= count || result !== expected[received] ||
                last !== (burst ? received%16 == 15 : received + 1 == count))
                $fatal(1, "tq mode=%d log2=%d inverse=%d dst=%d skip=%d case=%0d pos=%0d got=%h expected=%h",
                       check_dequant, log2_size, inverse, dst, skip, transform_cases + dequant_cases,
                       received, result, expected[received]);
            if (received == 0) first_output = cycle;
            received++;
        end
    end

    task automatic run_block(input int fd);
        int cfg_cycle, groups;
        bit nonzero;
        nonzero = 0;
        count = 1 << (2 * log2_size);
        received = 0;
        for (int i = 0; i < count; ++i)
            if ($fscanf(fd, "%h %h", inputs[i], expected[i]) != 2) $fatal(1, "Incomplete TU vector");
        if (!check_dequant) begin
            @(negedge clk);
            cfg_valid = 1;
            do @(posedge clk); while (!cfg_ready);
            cfg_cycle = cycle;
            @(negedge clk);
            cfg_valid = 0;
        end
        for (int i = 0; i < count; ++i) begin
            input_sample = inputs[i];
            if (input_sample != 0) nonzero = 1;
            input_valid = 1;
            input_last = i + 1 == count;
            do @(posedge clk); while (!(check_dequant ? dq_ready : tf_ready));
            last_input = cycle;
            @(negedge clk);
        end
        input_valid = 0;
        wait (received == count);
        @(negedge clk);
        if (check_dequant) begin
            dequant_cases++;
            dequant_samples += longint'(count);
            if (log2_size == 2) begin
                captured[effective_qp] = 1;
                for (int i = 0; i < 16; i++) begin
                    burst_in[16*effective_qp+i] = inputs[i];
                    burst_out[16*effective_qp+i] = expected[i];
                end
            end
        end else begin
            transform_cases++;
            transform_samples += longint'(count);
            if (seed == 0) begin
                // N lines per pass, one issue per pair of input/output groups.
                groups = (1 << log2_size) / (WIDE ? 8 : 4);
                if (groups == 0) groups = 1;
                if (first_output-last_input !=
                    (skip!=0 || !nonzero ? 2 : 2*(1<<log2_size)*groups*groups+14))
                    $fatal(1, "Unexpected transform latency at log2N=%0d", log2_size);
                if (skip == 0 && dst == 0 && inverse == 0 && nonzero)
                    latency[log2_size] = first_output - last_input;
            end
            // With the testbench's one idle cycle between blocks, the inverse
            // configuration follows the forward block of the same size.
            if (seed == 0 && skip == 0 && dst == 0) begin
                if (inverse == 0) previous_config[log2_size] = cfg_cycle;
                else if (cfg_cycle - previous_config[log2_size] > period[log2_size])
                    period[log2_size] = cfg_cycle - previous_config[log2_size];
            end
        end
    endtask

    // Replay one C++ 4x4 vector per QP without draining between blocks.
    // Alternating 0,51,1,50,... stresses the shift associated with each level.
    task automatic run_dequant_burst;
        int qp, addr, first_input;
        if (!(&captured)) $fatal(1, "Missing QP in Dequant coverage");
        burst = 1;
        log2_size = 2;
        received = 0;
        count = 52*16;
        for (int i = 0; i < count; i++) begin
            qp = i/32;
            if (i%32 >= 16) qp = 51-qp;
            addr = 16*qp+i%16;
            effective_qp = qp;
            expected[i] = burst_out[addr];
            input_sample = burst_in[addr];
            input_valid = 1;
            input_last = i%16 == 15;
            do @(posedge clk); while (!dq_ready);
            if (i == 0) first_input = cycle;
            @(negedge clk);
        end
        input_valid = 0;
        wait (received == count);
        if (seed == 0 && (first_output-first_input != 2 || cycle-first_output != count-1))
            $fatal(1, "Dequant latency or throughput regression");
        @(negedge clk);
    endtask

    initial begin
        int transform_fd, dequant_fd, size_in, qp_in;
        for (int i = 2; i <= 5; i++) period[i] = 0;
        transform_fd = $fopen("transform.vec", "r");
        dequant_fd = $fopen("dequant.vec", "r");
        if (transform_fd == 0 || dequant_fd == 0) $fatal(1, "Missing Transform/Dequant vectors");
        repeat (3) @(negedge clk);
        rst_n = 1;
        while ($fscanf(transform_fd, "%d %d %d %d %d", log2_size, inverse, dst, skip, rotate) == 5)
            run_block(transform_fd);
        check_dequant = 1;
        while ($fscanf(dequant_fd, "%d %d", size_in, qp_in) == 2) begin
            log2_size = size_in;
            effective_qp = qp_in;
            run_block(dequant_fd);
        end
        run_dequant_burst();
        if (transform_cases == 0 || dequant_cases == 0) $fatal(1, "No TU cases tested");
        if (seed == 0)
            for (int i = 2; i <= 5; i++)
                $display("DCT N=%0d last_input_to_first_output=%0d cfg_interval=%0d", 1 << i, latency[i], period[i]);
        $display("PASS TQ transform=%0d samples=%0d dequant=%0d samples=%0d extra_burst=832 seed=%0d",
                 transform_cases, transform_samples, dequant_cases, dequant_samples, seed);
        $finish;
    end

    initial begin
        #1000000000;
        $fatal(1, "Transform test timed out");
    end
endmodule
