// One CTU per start. The input arrays have synchronous, one-cycle reads.
`timescale 1ns/1ps
module partition_profile_tb;
    bit ap_clk, ap_rst=1, ap_start;
    wire ap_done,ap_ready,ap_idle,rate_ap_vld,distortion_ap_vld;
    int w,h,qp;
    wire [31:0] ap_return;
    wire [63:0] rate,distortion;
    logic [63:0] bits_mem[0:84],dist_mem[0:84],leafBits_q0,leafDist_q0;
    logic [31:0] flags[0:84],splitFlag_q0,expected[0:255];
    logic [7:0] skips[0:84],nxns[0:84],skip_q0,nxn_q0;
    wire [6:0] leafBits_address0,leafDist_address0,splitFlag_address0,skip_address0,nxn_address0;
    wire leafBits_ce0,leafDist_ce0,splitFlag_ce0,skip_ce0,nxn_ce0;
    wire [7:0] tus_address0;
    wire tus_ce0,tus_we0;
    wire [31:0] tus_d0;
    logic [63:0] ref_rate,ref_dist;
    int fd,rc,n,cycles,begin_cycle,outputs,checked;
    bit saw_rate,saw_dist;
    partition dut(.*);
    always #2 ap_clk=!ap_clk;
    always @(posedge ap_clk) begin
        cycles++;
        if(leafBits_ce0) leafBits_q0<=bits_mem[leafBits_address0];
        if(leafDist_ce0) leafDist_q0<=dist_mem[leafDist_address0];
        if(splitFlag_ce0) splitFlag_q0<=flags[splitFlag_address0];
        if(skip_ce0) skip_q0<=skips[skip_address0];
        if(nxn_ce0) nxn_q0<=nxns[nxn_address0];
        if(!ap_rst) begin
            if(tus_ce0 && tus_we0) begin
                if(outputs>=n || tus_address0!==outputs[7:0] || tus_d0!==expected[outputs])
                    $fatal(1,"TU list mismatch %0d %0d",checked,outputs);
                outputs++;
            end
            if(rate_ap_vld) begin
                if(rate!==ref_rate) $fatal(1,"rate mismatch");
                saw_rate=1;
            end
            if(distortion_ap_vld) begin
                if(distortion!==ref_dist) $fatal(1,"distortion mismatch");
                saw_dist=1;
            end
            if(ap_done) begin
                if(!saw_rate || !saw_dist || outputs!=n || ap_return!==n)
                    $fatal(1,"incomplete CTU %0d",checked);
                $display("REDUCE qp=%0d cycles=%0d",qp,cycles-begin_cycle-1);
                checked++;
            end
            if(cycles-begin_cycle>20000) $fatal(1,"timeout");
        end
    end
    initial begin
        fd=$fopen("all.vec","r");
        if(!fd) $fatal(1,"cannot read all.vec");
        repeat(6) @(negedge ap_clk);
        ap_rst=0;
        while(1) begin
            rc=$fscanf(fd,"%d %d %d %d %d %d",w,h,qp,n,ref_rate,ref_dist);
            if(rc==-1 && $feof(fd)) break;
            if(rc!=6 || n<1 || n>256) $fatal(1,"bad header");
            for(int j=0;j<85;j++)
                if($fscanf(fd,"%d %d %d %d %d",bits_mem[j],dist_mem[j],flags[j],skips[j],nxns[j])!=5)
                    $fatal(1,"bad input");
            for(int j=0;j<n;j++)
                if($fscanf(fd,"%d",expected[j])!=1) $fatal(1,"bad TU");
            outputs=0; saw_rate=0; saw_dist=0; begin_cycle=cycles;
            ap_start=1;
            @(negedge ap_clk);
            ap_start=0;
            while(!ap_done) @(negedge ap_clk);
            @(negedge ap_clk);
        end
        $display("PASS partition %0d CTUs",checked);
        $finish;
    end
endmodule
