`timescale 1ns/1ps
module cabac_bist_tb;
    bit clk,rst_n;
    wire done,failed;
    wire [19:0] cycles;
    wire [15:0] byte_index;
    cabac_bist unit_test(.*);
    always #2 clk=!clk;
    initial begin
        repeat(8) @(negedge clk);
        rst_n=1;
        repeat(1100000) begin
            @(negedge clk);
            if (unit_test.out_valid && unit_test.sink_ready &&
                ^{unit_test.last,unit_test.data,unit_test.expected}===1'bx)
                $fatal(1,"unknown byte");
            if (done===1) begin
                if (failed!==$test$plusargs("FAULT") || (failed && byte_index!==7))
                    $fatal(1,"unexpected CABAC status at %0d",byte_index);
                $display("PASS CABAC_BIST fault=%0d cycles=%0d index=%0d",failed,cycles,byte_index);
                $finish;
            end
        end
        $fatal(1,"timeout");
    end
endmodule
