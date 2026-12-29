// Observe the 32-bit transfer master. Sample after completion, clear before
// the next job, only with no outstanding AXI requests. An error invalidates
// the entire destination. A write byte count counts issued strobes, not ACKs.
module dma_status (
    input logic clk, rst_n, clear,
    input logic rvalid, rready, bvalid, bready, wvalid, wready,
    input logic [1:0] rresp, bresp,
    input logic [3:0] wstrb,
    output logic read_error, write_error,
    output logic [31:0] read_beats, write_bytes, write_wait
);
    always_ff @(posedge clk) begin
        if (!rst_n || clear) begin
            read_error <= 0;
            write_error <= 0;
            read_beats <= 0;
            write_bytes <= 0;
            write_wait <= 0;
        end else begin
            if (rvalid && rready) begin
                read_beats <= read_beats + 1'b1;
                if (rresp[1]) read_error <= 1;
            end
            if (bvalid && bready && bresp[1]) write_error <= 1;
            if (wvalid && !wready) write_wait <= write_wait + 1'b1;
            if (wvalid && wready)
                write_bytes <= write_bytes + wstrb[0] + wstrb[1] + wstrb[2] + wstrb[3];
        end
    end
endmodule
