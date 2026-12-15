`timescale 1ns/1fs
// XSim with the Xilinx primitive models. Includes the differential input,
// MMCM lock, reset synchronizer and LED wiring, with no external reset.
module tb_zcu104_bist;
    logic clk_p = 0;
    wire [3:0] led;
    always #1.666667 clk_p = !clk_p;
    zcu104_bist board(.clk_300_p(clk_p), .clk_300_n(!clk_p), .led(led));

    initial begin
        wait (led[3] === 1'b1 || led[3:1] === 3'b011);
        repeat (100) @(negedge clk_p);
        if (led[3:1] !== 3'b011) $fatal(1, "BIST status error %b", led);
        $display("PASS ZCU104 clock, reset and both BIST results");
        $finish;
    end
    initial begin
        #2000000;
        $fatal(1, "BIST did not finish, LEDs %b", led);
    end
endmodule
