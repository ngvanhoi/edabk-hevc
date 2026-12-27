// A request describes one TU or two independent TUs. The producer retains
// each lane's configuration and memories until the completion is consumed.
// Both streams of a lane must drain before its intra_tq pulses lane_done.
module tu_dispatch (
    input logic clk, rst_n,
    input logic request_valid, paired,
    output logic request_ready,
    input logic [1:0] lane_ready, lane_done, lane_error,
    output logic [1:0] lane_start,
    output logic result_valid, error,
    input logic result_ready
);
    logic [1:0] pending;
    wire [1:0] mask = {paired, 1'b1};
    assign error = |lane_error;
    assign request_ready = rst_n && !error && !result_valid && pending == 0 &&
                           (lane_ready & mask) == mask;
    assign lane_start = request_valid && request_ready ? mask : 2'b0;
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            pending <= 0;
            result_valid <= 0;
        end else if (request_valid && request_ready) begin
            pending <= mask;
        end else if (pending != 0) begin
            pending <= pending & ~lane_done;
            if ((pending & ~lane_done) == 0) result_valid <= 1;
        end else if (result_ready) result_valid <= 0;
    end
endmodule
