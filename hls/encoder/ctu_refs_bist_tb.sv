`timescale 1ns/1ps
module ctu_refs_bist_tb;
    bit clk, rst_n;
    wire done,failed;
    wire [31:0] cycles,index;
    ctu_refs_bist dut(.*);
    always #2 clk=!clk;
    initial begin
        repeat (8) @(negedge clk);
        rst_n=1;
        for (int i=0;i<20500;i++) begin
            @(negedge clk);
            if (done) begin
                if ($isunknown({failed,index,cycles}) || failed!==$test$plusargs("FAULT") ||
                    index!=(failed ? 777 : 1035) || cycles>=20000)
                    $fatal(1,"failed=%b index=%0d cycles=%0d",failed,index,cycles);
                $display("PASS REFS_BIST fault=%0d index=%0d cycles=%0d",failed,index,cycles);
                $finish;
            end
        end
        $fatal(1,"timeout");
    end
endmodule
