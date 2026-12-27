`timescale 1ns/1ps
module pair_tb;
    bit clk, rst_n, request_valid, paired;
    integer cycles=0, fd, hints, outfile, num_tus, flag, luma=0, chroma=0;
    integer stalls=0, singles=0, issued_at=0;
    wire request_ready, result_valid, error;
    wire result_ready = cycles % 11 > 2;
    wire [1:0] lane_ready, lane_done, lane_start, lane_error;
`ifdef TU_PIPE_TEST
    `include "pipe_binding.svh"
`else
    tu_dispatch control(.*);
`endif
    trial_lane a(.clk,.rst_n,.cycles,.start(lane_start[0]),.ready(lane_ready[0]),
                 .done(lane_done[0]),.error(lane_error[0]));
    trial_lane #(.PHASE(3)) b(.clk,.rst_n,.cycles,.start(lane_start[1]),.ready(lane_ready[1]),
                 .done(lane_done[1]),.error(lane_error[1]));
    always #2 clk=!clk;
    always @(posedge clk) begin
        cycles<=cycles+1;
        if(rst_n && cycles-issued_at>500000) $fatal(1,"TU group timed out");
        if (rst_n && (error || (result_valid && |lane_start))) $fatal(1,"dispatch protocol");
    end

    initial begin
        if($test$plusargs("MIXED")) begin
            fd=$fopen("mixed.vec","r");
            hints=$fopen("mixed.pairs","r");
            outfile=$fopen("mixed.out","w");
        end else begin
            fd=$fopen("tu.vec","r");
            hints=$fopen("tu.pairs","r");
            outfile=$fopen("trial.out","w");
        end
        if(!fd || !hints || !outfile || $fscanf(fd,"%d",num_tus)!=1 || num_tus<1)
            $fatal(1,"missing trials");
        repeat(5) @(negedge clk);
        rst_n=1;
        for(int k=0;k<num_tus;k++) begin
            a.load_tu(fd,1);
            if($fscanf(hints,"%d",flag)!=1 || !(flag inside {0,1})) $fatal(1,"bad hint");
            paired=flag[0];
            if(paired) begin
                k++;
                if(k>=num_tus || $fscanf(hints,"%d",flag)!=1 || flag!=0) $fatal(1,"overlap");
                b.load_tu(fd,1);
                // MIXED deliberately pairs independent blocks of different sizes.
                if(!$test$plusargs("MIXED")) begin
                    if(a.s!=b.s || a.ts || b.ts || a.q!=b.q) $fatal(1,"bad pair");
                    if(a.comp==0 && b.comp==0) begin
                        for(int i=0;i<a.sz;i++) if(a.src[i]!==b.src[i]) $fatal(1,"different PU");
                        for(int i=0;i<=(2<<a.s);i++)
                            if(a.above[i]!==b.above[i] || a.side[i]!==b.side[i]) $fatal(1,"references");
                        luma++;
                    end else if(a.comp==1 && b.comp==2) chroma++;
                    else $fatal(1,"components");
                end
            end else singles++;
            request_valid=1;
            issued_at=cycles;
            do @(posedge clk); while(!request_ready);
`ifndef TU_PIPE_TEST
            if(lane_start!=={paired,1'b1}) $fatal(1,"wrong lanes");
`endif
            @(negedge clk);
            request_valid=0;
            while(!result_valid) @(negedge clk);
            while(!result_ready) begin
                stalls++;
                @(negedge clk);
                if(!result_valid || request_ready) $fatal(1,"lost completion");
            end
            a.check_tu(outfile);
            if(paired) b.check_tu(outfile);
            @(negedge clk);
        end
        if($fscanf(hints,"%d",flag)==1) $fatal(1,"extra hints");
        $fclose(outfile);
`ifdef TU_PIPE_TEST
        $display("OVERLAP forward_quant=%0d quant_inverse=%0d",fq_cycles,qi_cycles);
        if(luma+chroma>0 && (!fq_cycles || !qi_cycles)) $fatal(1,"no overlap");
`endif
        $display("PAIRS luma=%0d chroma=%0d singles=%0d result_stalls=%0d",luma,chroma,singles,stalls);
        $display("PROFILE total_cycles=%0d",cycles);
        $display("PASS %0d Intra TQ RTL transactions",num_tus);
        $finish;
    end
endmodule
