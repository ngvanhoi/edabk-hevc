// PL-only power-on test. No PS firmware, DDR or off-board loopback needed.
module zcu104_bist #(parameter integer OUT_DIV = 4) (
    input  wire       clk_300_p,
    input  wire       clk_300_n,
    output wire [3:0] led
);
    wire ref_clk, feedback, raw_clk, clk, locked;
    IBUFDS ref_input (.I(clk_300_p), .IB(clk_300_n), .O(ref_clk));
    MMCME4_BASE #(
        .CLKIN1_PERIOD(3.333), .DIVCLK_DIVIDE(3), .CLKFBOUT_MULT_F(10.0),
        .CLKOUT0_DIVIDE_F(1.0 * OUT_DIV)
    ) mmcm (
        .CLKIN1(ref_clk), .CLKFBOUT(feedback), .CLKFBIN(feedback),
        .RST(1'b0), .PWRDWN(1'b0), .LOCKED(locked), .CLKOUT0(raw_clk)
    );
    BUFG core_clock (.I(raw_clk), .O(clk));

    // Assert reset on loss of lock. Release it after four core clocks.
    (* ASYNC_REG = "TRUE" *) logic [3:0] startup = 0;
    logic rst_n;
    always_ff @(posedge clk or negedge locked) begin
        if (!locked) startup <= 0;
        else startup <= {startup[2:0], 1'b1};
    end
    assign rst_n = startup[3];

    logic [26:0] heartbeat = 0;
    wire tq_pass, cabac_pass, failed;
    always_ff @(posedge clk) begin
        heartbeat <= heartbeat + 1'b1;
    end

    hevc_bist test (.clk, .rst_n, .tq_pass, .cabac_pass, .failed);
    assign led = {failed, cabac_pass, tq_pass, heartbeat[26]};
endmodule
