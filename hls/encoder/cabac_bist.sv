// Replay one single-slice CTU from a synchronous on-chip command ROM.
// Output includes RBSP bytes and TLAST, before emulation prevention.
module cabac_bist(
    input logic clk, rst_n,
    output logic done, failed,
    output logic [19:0] cycles,
    output logic [15:0] byte_index
);
    `include "cabac_sizes.svh"
    logic [63:0] source[0:COMMANDS-1], command;
    logic [8:0] golden[0:BYTES-1], expected;
    logic [15:0] addr;
    logic valid;
    wire ready, out_valid, last, error;
    wire [7:0] data;
    // Periodically block the receiver, including a 64-cycle burst.
    wire sink_ready = !done && |cycles[8:6];
    wire take = out_valid && sink_ready;
    initial begin
        $readmemh("commands.mem",source);
        $readmemh("bytes.mem",golden);
    end
    cabac_tile_top #(.BUFFER_IO(1)) dut(
        .clk,.rst_n,.s_axis_tvalid(valid),.s_axis_tready(ready),.s_axis_tdata(command),
        .m_axis_tvalid(out_valid),.m_axis_tready(sink_ready),.m_axis_tlast(last),
        .m_axis_tdata(data),.protocol_error(error)
    );
    always_ff @(posedge clk) begin
        if ((!valid || ready) && addr<COMMANDS) command <= source[addr];
        if (take && byte_index<BYTES-1) expected <= golden[byte_index+1'b1];
        else expected <= golden[byte_index];
        if (!rst_n) begin
            valid <= 0;
            addr <= 0;
            done <= 0;
            failed <= 0;
            cycles <= 0;
            byte_index <= 0;
        end else if (!done) begin
            cycles <= cycles + 1'b1;
            if (!valid || ready) begin
                valid <= addr<COMMANDS;
                if (addr<COMMANDS) addr <= addr+1'b1;
            end
            if (error || &cycles || (take && {last,data}!=expected)) begin
                failed <= 1;
                done <= 1;
            end else if (take) begin
                if (byte_index==BYTES-1) begin
                    failed <= !last || addr!=COMMANDS || valid;
                    done <= 1;
                end else byte_index <= byte_index+1'b1;
            end
        end
    end
endmodule
