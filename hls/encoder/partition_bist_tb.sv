`timescale 1ns/1ps
module partition_bist_tb;
    bit clk, rst_n;
    wire done, failed;
    wire [15:0] cycles;
    wire [10:0] index_tu;
    partition_bist dut(.*);
    always #2 clk=!clk;
    initial begin
        repeat(6) @(negedge clk);
        rst_n=1;
        repeat(70000) begin
            @(negedge clk);
            if (done===1) begin
                if (failed!==$test$plusargs("FAULT") || (failed && index_tu!==3))
                    $fatal(1,"unexpected status at TU %0d",index_tu);
                $display("PASS BIST fault=%0d cycles=%0d index=%0d",failed,cycles,index_tu);
                $finish;
            end
        end
        $fatal(1,"BIST timeout");
    end
endmodule
