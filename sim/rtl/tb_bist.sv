`timescale 1ns/1ps
module tb_bist;
    logic clk=0, rst_n=0;
    logic tq_pass, cabac_pass, failed;
    always #2 clk=!clk;
    hevc_bist dut(.*);
    initial begin
        repeat (4) @(negedge clk);
        rst_n=1;
        repeat (1100000) begin
            @(negedge clk);
            if (failed) begin
                if ($test$plusargs("EXPECT_ERROR") && {dut.tq_bad,dut.cabac_bad} === 2'b01)
                    $display("PASS BIST rejected incorrect CABAC reference");
                else if ($test$plusargs("EXPECT_TQ_ERROR") && {dut.tq_bad,dut.cabac_bad} === 2'b10)
                    $display("PASS BIST rejected incorrect TQ reference");
                else $fatal(1,"BIST failed: tq=%b cabac=%b",dut.tq_bad,dut.cabac_bad);
                $finish;
            end
        end
        if ($test$plusargs("EXPECT_ERROR") || $test$plusargs("EXPECT_TQ_ERROR") ||
            {tq_pass,cabac_pass,failed} !== 3'b110)
            $fatal(1,"Unexpected BIST status");
        $display("PASS BIST TQ and CABAC, no watchdog timeout");
        $finish;
    end
endmodule
