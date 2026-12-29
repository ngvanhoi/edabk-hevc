`timescale 1ns/1ps
module tb_cabac;
    logic clk = 0, rst_n = 0;
    always #5 clk = !clk;
    `include "ready_pattern.svh"

    logic [63:0] command;
    logic input_valid = 0, input_ready;
    logic [7:0] result;
    logic output_valid, output_last, protocol_error;
    logic stalled = 0;
    logic [8:0] stalled_word;
    int expected_fd, stream_fd = 0;
    int packet_count = 0, bytes = 0, planned_packets = 0;
    int consecutive = 0, longest_burst = 0;
    int first_cycle = 0, last_cycle = 0, bin_count = 0;
    int ctx_count = 0, ep_count = 0, trm_count = 0;
    bit replay;
    bit long_stall, continuous;
    wire sink_ready = long_stall ? (cycle%1024 >= 512) : (continuous || ready_pattern);
    int init_cycles, blocked_core, syntax_cycles, input_gap, drain_cycles;
    int shift_ctx, sink_wait, burst_wait, max_wait;
    bit finishing;

`ifdef CABAC_BUFFER_IO
    cabac_tile_top #(.BUFFER_IO(1)) dut (
`else
    cabac_tile_top dut (
`endif
        .clk, .rst_n, .s_axis_tdata(command), .s_axis_tvalid(input_valid), .s_axis_tready(input_ready),
        .m_axis_tdata(result), .m_axis_tvalid(output_valid), .m_axis_tready(sink_ready),
        .m_axis_tlast(output_last), .protocol_error
    );

    always @(posedge clk) if (rst_n) begin
        int expected;
        if (protocol_error) $fatal(1, "CABAC reported invalid command");
        if (input_valid && input_ready && first_cycle == 0) first_cycle = cycle;
        if (dut.coeff.count > 16 || dut.coeff.banks_used > 2)
            $fatal(1, "CABAC coefficient queue overflow");
        if (dut.coeff.write_level && dut.coeff.fetch && dut.coeff.can_emit &&
            dut.coeff.read_bank == dut.coeff.write_bank)
            $fatal(1, "CABAC coefficient bank overwritten while being read");
        if (stalled && (!output_valid || {output_last, result} !== stalled_word))
            $fatal(1, "CABAC changed output under backpressure");
        stalled = output_valid && !sink_ready;
        stalled_word = {output_last, result};
        // Classify each clock once, from the first command to each TLAST.
        // Output waits and renormalization overlap these categories.
        if (first_cycle != 0) begin
            if (stalled) begin
                sink_wait++;
                burst_wait++;
                if (burst_wait>max_wait) max_wait=burst_wait;
            end else burst_wait=0;
            if (dut.emitter.core.in_transfer) begin
                case (dut.emitter.core.opcode)
                    0: init_cycles++;
                    1: if (dut.emitter.core.shifted_bits!=dut.emitter.core.bits_left) shift_ctx++;
                    2,3: ;
                    5: begin finishing=1; drain_cycles++; end
                    default: syntax_cycles++;
                endcase
            end else if (dut.emitter.core.initializing) init_cycles++;
            else if (finishing) drain_cycles++;
            else if (!dut.emitter.core.s_axis_tready) blocked_core++;
            else if (input_ready && !input_valid) input_gap++;
            else syntax_cycles++;
        end
        if (dut.emitter.core.in_transfer && dut.emitter.core.opcode >= 1 && dut.emitter.core.opcode <= 3) begin
            case (dut.emitter.core.opcode)
                1: ctx_count++;
                2: ep_count++;
                3: trm_count++;
                default: ;
            endcase
            bin_count = bin_count + 1;
            consecutive = consecutive + 1;
            if (consecutive > longest_burst) longest_burst = consecutive;
        end else consecutive = 0;
        if (output_valid && sink_ready) begin
            if ($fscanf(expected_fd, "%h", expected) != 1 || {output_last, result} !== expected[8:0])
                $fatal(1, "CABAC byte %0d, packet %0d: got %h expected %h", bytes, packet_count,
                       {output_last, result}, expected);
            bytes = bytes + 1;
            if (replay) begin
                if (stream_fd == 0) stream_fd = $fopen($sformatf("rtl.%0d.rbsp", packet_count), "wb");
                if (stream_fd == 0) $fatal(1, "Cannot open RTL RBSP file");
                $fwrite(stream_fd, "%c", result);
            end
            if (output_last) begin
                finishing=0;
                $display("SERVICE init=%0d blocked=%0d gap=%0d syntax=%0d drain=%0d shift_ctx=%0d sink=%0d max_wait=%0d",
                         init_cycles,blocked_core,input_gap,syntax_cycles,drain_cycles,shift_ctx,sink_wait,max_wait);
                last_cycle = cycle;
                packet_count = packet_count + 1;
                if (replay) $fclose(stream_fd);
                stream_fd = 0;
            end
        end
    end

    initial begin
        int commands, extra;
        logic [63:0] word;
        replay = $test$plusargs("REPLAY");
        long_stall = $test$plusargs("LONG_STALL");
        continuous = $test$plusargs("CONTINUOUS");
        commands = $fopen("cabac.commands", "r");
        expected_fd = $fopen("cabac.bytes", "r");
        if (commands == 0 || expected_fd == 0) $fatal(1, "Missing CABAC vectors");
        repeat (3) @(negedge clk);
        rst_n = 1;
        while ($fscanf(commands, "%h", word) == 1) begin
            // Exercise bubbles in raster input as well as output stalls.
            if (replay && !continuous && seed != 0 && random_state[4:0] == 0) begin
                @(negedge clk);
                input_valid = 0;
            end
            @(negedge clk);
            command = word;
            input_valid = 1;
            if (word == 64'ha000) planned_packets++;
            do @(posedge clk); while (!input_ready);
        end
        @(negedge clk);
        input_valid = 0;
        if (planned_packets == 0) $fatal(1, "No CABAC packets in vector file");
        wait (packet_count == planned_packets);
        repeat (8) @(negedge clk);
        if ($fscanf(expected_fd, "%h", extra) == 1) $fatal(1, "Missing CABAC output bytes");
        if (!replay && longest_burst < 202) $fatal(1, "II=1 burst not observed");
        // The outstanding-byte vector includes 96 adjacent 32-bin packets.
        if (!replay && seed == 0 && longest_burst < 96*32)
            $fatal(1, "Bubbles between bypass packets");
        // Inclusive interval from the first INIT handshake to the final TLAST.
        $display("PASS CABAC packets=%0d bytes=%0d consecutive_bins=%0d seed=%0d bins=%0d cycles=%0d ctx=%0d ep=%0d trm=%0d",
                 packet_count, bytes, longest_burst, seed, bin_count, last_cycle-first_cycle+1,
                 ctx_count, ep_count, trm_count);
        $finish;
    end

    initial begin
        #1000000000;
        $fatal(1, "CABAC test timed out");
    end
endmodule
