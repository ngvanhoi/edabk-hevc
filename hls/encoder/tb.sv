`timescale 1ns/1ps
module tb;
    logic [31:0] first_ctx,scan_data,group_data,price_data,prices[0:511],scans[0:1023],groups[0:63];
    wire scan_en,group_en,price_en;
    wire [9:0] scan_addr;
    wire [5:0] group_addr;
    wire [8:0] price_addr;
    bit clk,rst_n,start;
    always #2 clk=!clk;
    integer fd,s,m,q,total,sz,nq,nr,cycles;
    integer start_cycle, latency[2:5], count[2:5];
    integer eff,comp,order_id,ctx,hide,ts,rot,use_dst,outfile,num_tus;
    logic [15:0] actual[0:1023];
    logic [7:0] pixels[0:1023];
    wire ready,done,error,level_valid,level_last,rec_valid,rec_last;
    wire [6:0] a0,a1,b0,b1;
    wire [9:0] addr;
    wire [15:0] level;
    wire [7:0] reconstructed;
    wire [31:0] abs_sum;
    logic [7:0] top0,top1,left0,left1,original;
    logic [7:0] above[0:64],side[0:64],src[0:1023],exp_rec[0:1023];
    logic [15:0] exp_level[0:1023];
    wire rec_ready=cycles%5!=0;
    wire level_ready=cycles%7>1;
    intra_tq dut(.*,.log_size(s[2:0]),.mode(m[7:0]),.qp(q[5:0]),.effective_qp(eff[5:0]),
        .component_id(comp[1:0]),.scan(order_id[1:0]),.cbf(ctx[2:0]),.sdh(hide[0]),.skip(ts[0]),
        .rotate(rot[0]),.dst(use_dst[0]),.smoothing(1'b1),.strong_filter(1'b1));
    always @(posedge clk) begin
        cycles<=cycles+1;
        if(scan_en) scan_data<=scans[scan_addr];
        if(group_en) group_data<=groups[group_addr];
        if(price_en) price_data<=prices[price_addr];
        if(cycles>100000000 || error) $fatal(1,"timeout or protocol error");
        top0<=above[a0]; top1<=above[a1]; left0<=side[b0]; left1<=side[b1]; original<=src[addr];
        if(level_valid && level_ready) begin
            if(level!==exp_level[nq] || level_last!==(nq==sz-1) || abs_sum!==total)
                $fatal(1,"level log2=%d mode=%d idx=%d got=%h expected=%h sum=%d expected=%d",s,m,nq,level,exp_level[nq],abs_sum,total);
            actual[nq]=level; nq++;
        end
        if(rec_valid && rec_ready) begin
            if(reconstructed!==exp_rec[nr] || rec_last!==(nr==sz-1))
                $fatal(1,"rec log2=%d mode=%d idx=%d got=%d expected=%d",s,m,nr,reconstructed,exp_rec[nr]);
            pixels[nr]=reconstructed; nr++;
        end
    end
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
            if(outfile) begin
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
            @(negedge clk);
            while(!ready) @(negedge clk);
            start_cycle=cycles;
            start=1; @(negedge clk); start=0;
            while(!done) @(negedge clk);
            latency[s]+=cycles-start_cycle;
            count[s]++;
            if(outfile) begin
                $fdisplay(outfile,"%0d %0d",sz,abs_sum);
                for(int i=0;i<sz;i++) $fdisplay(outfile,"%0d %0d",$signed(actual[i]),pixels[i]);
            end
            if(nq!=sz || nr!=sz) $fatal(1,"wrong count");
        end
        if(outfile) $fclose(outfile);
        for(int j=2;j<=5;j++)
            $display("PROFILE size=%0d trials=%0d active_cycles=%0d",1<<j,count[j],latency[j]);
        $display("PROFILE total_cycles=%0d",cycles);
        $display("PASS %0d Intra TQ RTL transactions",num_tus);
        $finish;
    end

endmodule
