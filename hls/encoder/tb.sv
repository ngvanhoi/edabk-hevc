`timescale 1ns/1ps
module trial_lane #(parameter int PHASE=0) (
    input wire clk,rst_n,start,
    input integer cycles,
    output wire ready,done,error
);
    logic [31:0] first_ctx,scan_data,group_data,price_data,prices[0:511],scans[0:1023],groups[0:63];
    wire scan_en,group_en,price_en;
    wire [9:0] scan_addr;
    wire [5:0] group_addr;
    wire [8:0] price_addr;
    integer s,m,q,total,sz,nq,nr;
    integer quant_cycles[2:5], transform_cycles[2:5];
    integer eff,comp,order_id,ctx,hide,ts,rot,use_dst;
    logic [15:0] actual[0:1023];
    logic [7:0] pixels[0:1023];
    wire level_valid,level_last,rec_valid,rec_last;
    wire [6:0] a0,a1,b0,b1;
    wire [9:0] addr;
    wire [15:0] level;
    wire [7:0] reconstructed;
    wire [31:0] abs_sum;
    logic [31:0] captured_sum;
    logic [7:0] top0,top1,left0,left1,original;
    logic [7:0] above[0:64],side[0:64],src[0:1023],exp_rec[0:1023];
    logic [15:0] exp_level[0:1023];
    bit stress;
    initial stress=$test$plusargs("MIXED");
    wire rec_ready=(cycles+PHASE)%5!=0 && (!stress || cycles%977>310);
    wire level_ready=(cycles+PHASE)%7>1 && (!stress || cycles%503>215);
`ifndef TU_PIPE_TEST
    intra_tq dut(.*,.log_size(s[2:0]),.mode(m[7:0]),.qp(q[5:0]),.effective_qp(eff[5:0]),
        .component_id(comp[1:0]),.scan(order_id[1:0]),.cbf(ctx[2:0]),.sdh(hide[0]),.skip(ts[0]),
        .rotate(rot[0]),.dst(use_dst[0]),.smoothing(1'b1),.strong_filter(1'b1));
`endif
    always @(posedge clk) begin
`ifndef TU_PIPE_TEST
`ifdef DIRECT_PARALLEL
        if(rst_n && !ready && !error) begin
            if(dut.tq.quant.state == dut.tq.quant.RUN)
                quant_cycles[s]++;
            if(dut.tq.forward_path.state == dut.tq.forward_path.ISSUE ||
               dut.tq.inverse_path.state == dut.tq.inverse_path.ISSUE)
                transform_cycles[s]++;
        end
`endif
`endif
        if(scan_en) scan_data<=scans[scan_addr];
        if(group_en) group_data<=groups[group_addr];
        if(price_en) price_data<=prices[price_addr];
        if(cycles>100000000 || error) $fatal(1,"timeout or protocol error");
        top0<=above[a0]; top1<=above[a1]; left0<=side[b0]; left1<=side[b1]; original<=src[addr];
        if(level_valid && level_ready) begin
            if(level!==exp_level[nq] || level_last!==(nq==sz-1) || abs_sum!==total)
                $fatal(1,"level log2=%d mode=%d idx=%d got=%h expected=%h sum=%d expected=%d",s,m,nq,level,exp_level[nq],abs_sum,total);
            if(nq==0) captured_sum=abs_sum;
            actual[nq]=level; nq++;
        end
        if(rec_valid && rec_ready) begin
            if(reconstructed!==exp_rec[nr] || rec_last!==(nr==sz-1))
                $fatal(1,"rec log2=%d mode=%d idx=%d got=%d expected=%d",s,m,nr,reconstructed,exp_rec[nr]);
            pixels[nr]=reconstructed; nr++;
        end
    end
    initial for(int j=2;j<=5;j++) begin
        quant_cycles[j]=0; transform_cycles[j]=0;
    end
    task automatic load_tu(input integer fd, input bit replay);
        if(replay) begin
            if($fscanf(fd," TU %d %d %d %d %d %d %d %d %d %d %d %d",s,m,q,total,eff,comp,order_id,ctx,hide,ts,rot,use_dst)!=12)
                $fatal(1,"bad trial");
        end else begin
            if($fscanf(fd,"%d %d %d %d",s,m,q,total)!=4) $fatal(1,"bad header");
            eff=q; comp=0; order_id=0; ctx=0; hide=1; ts=0; rot=0; use_dst=s==2;
        end
        sz=1<<(2*s); nq=0; nr=0;
        if($fscanf(fd,"%d",first_ctx)!=1) $fatal(1,"context");
        for(int i=0;i<512;i++) if($fscanf(fd,"%d",prices[i])!=1) $fatal(1,"price");
        for(int i=0;i<sz;i++) if($fscanf(fd,"%d",scans[i])!=1) $fatal(1,"scan");
        for(int i=0;i<sz/16;i++) if($fscanf(fd,"%d",groups[i])!=1) $fatal(1,"group");
        for(int i=0;i<=(2<<s);i++)
            if($fscanf(fd,"%d %d",above[i],side[i])!=2) $fatal(1,"bad refs");
        for(int i=0;i<sz;i++)
            if($fscanf(fd,"%d %d %d",src[i],exp_level[i],exp_rec[i])!=3) $fatal(1,"bad data");
    endtask
    task automatic check_tu(input integer outfile);
        if(outfile) begin
            // A shared pipeline may already expose the second slot's sum.
            $fdisplay(outfile,"%0d %0d",sz,captured_sum);
            for(int i=0;i<sz;i++) $fdisplay(outfile,"%0d %0d",$signed(actual[i]),pixels[i]);
        end
        if(nq!=sz || nr!=sz) $fatal(1,"wrong count");
    endtask
endmodule

module tb;
    bit clk,rst_n,start;
    wire ready,done,error;
    integer fd,outfile,num_tus,cycles,start_cycle,latency[2:5],count[2:5];
    trial_lane lane(.*);
    always #2 clk=!clk;
    always @(posedge clk) cycles<=cycles+1;
    initial begin
        cycles=0;
        for(int j=2;j<=5;j++) begin latency[j]=0; count[j]=0; end
        fd=$fopen("tu.vec","r");
        if(!fd) $fatal(1,"no vectors");
        repeat(5) @(negedge clk);
        rst_n=1;
        outfile=0;
        if($test$plusargs("TRIALS")) begin
            if($fscanf(fd,"%d",num_tus)!=1) $fatal(1,"count");
            outfile=$fopen("trial.out","w");
            if(!outfile || num_tus<1) $fatal(1,"no replay output");
        end else num_tus=28;
        for(int k=0;k<num_tus;k++) begin
            lane.load_tu(fd,outfile!=0);
            @(negedge clk);
            while(!ready) @(negedge clk);
            start_cycle=cycles;
            start=1; @(negedge clk); start=0;
            while(!done) @(negedge clk);
            latency[lane.s]+=cycles-start_cycle;
            count[lane.s]++;
            lane.check_tu(outfile);
        end
        if(outfile) $fclose(outfile);
`ifdef DIRECT_PARALLEL
        for(int j=2;j<=5;j++)
            $display("STAGES size=%0d quant_run=%0d transform_issue=%0d",1<<j,lane.quant_cycles[j],lane.transform_cycles[j]);
`endif
        for(int j=2;j<=5;j++)
            $display("PROFILE size=%0d trials=%0d active_cycles=%0d",1<<j,count[j],latency[j]);
        $display("PROFILE total_cycles=%0d",cycles);
        $display("PASS %0d Intra TQ RTL transactions",num_tus);
        $finish;
    end

endmodule
