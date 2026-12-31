// Self-check the CU decision stage without a CPU. ROMs are made by partition_bist.py.
// Keep rst_n low for at least 5 clocks. done and failed latch until reset.
module partition_bist (
    input logic clk, rst_n,
    output logic done, failed,
    output logic [15:0] cycles,
    output logic [10:0] index_tu
);
    `include "bist_size.svh"
    logic [191:0] stimulus [0:339];
    logic [160:0] golden [0:NUM_TUS-1];
    logic [191:0] word_in;
    logic [160:0] expected;
    logic [8:0] rd;
    logic [6:0] slot;
    logic valid, last;
    wire ready, out_valid, out_last, packet_error;
    wire [159:0] result;
    initial begin
        $readmemh("bist_input.mem",stimulus);
        $readmemh("bist_expected.mem",golden);
    end

    partition_axis stream (
        .clk(clk), .rst_n(rst_n), .s_axis_tvalid(valid), .s_axis_tdata(word_in),
        .s_axis_tlast(last), .s_axis_tready(ready), .m_axis_tdata(result),
        .m_axis_tvalid(out_valid), .m_axis_tready(!done), .m_axis_tlast(out_last),
        .packet_error(packet_error)
    );

    always_ff @(posedge clk) begin
        if (!valid || ready) begin
            if (rd<340) word_in <= stimulus[rd];
        end
        if (!rst_n) begin
            rd <= 0;
            slot <= 0;
            valid <= 0;
            last <= 0;
        end else if (!done && (!valid || ready)) begin
            valid <= rd<340;
            last <= slot==84;
            if (rd<340) begin
                rd <= rd+1'b1;
                slot <= slot==84 ? 0 : slot+1'b1;
            end
        end
    end

    // The stream needs a complete CTU before any result. During that
    // interval index_tu is zero, so the ROM register needs no reset mux.
    always_ff @(posedge clk) begin
        if (out_valid && !done && index_tu<NUM_TUS-1)
            expected <= golden[index_tu+1'b1];
        else expected <= golden[index_tu];
        if (!rst_n) begin
            done <= 0;
            failed <= 0;
            cycles <= 0;
            index_tu <= 0;
        end else if (!done) begin
            cycles <= cycles + 1'b1;
            if (packet_error || cycles==16'hfffe ||
                (out_valid && {out_last,result}!=expected)) begin
                failed <= 1;
                done <= 1;
            end else if (out_valid) begin
                if (index_tu==NUM_TUS-1) begin
                    failed <= !out_last || rd!=340 || valid;
                    done <= 1;
                end else index_tu <= index_tu+1'b1;
            end
        end
    end
endmodule
