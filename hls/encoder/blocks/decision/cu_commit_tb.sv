`timescale 1ns/1ps
module cu_commit_tb;
    bit clk,rst_n,frame_valid,ref_ready,job_valid,repair_valid,repair_last,out_ready;
    logic [12:0] frame_width,frame_height;
    logic [5:0] qp;
    logic [31:0] estimated_bins,bin_limit,orig_q0,recon_q0,repair_data;
    logic [63:0] rates_q0,syntax_q0;
    logic [7:0] flags_q0;
    wire frame_ready,ctu_done,frame_done,error,ref_valid,ref_last,job_ready;
    wire [11:0] ctu_x,ctu_y;
    wire [6:0] ctu_w,ctu_h;
    wire [1:0] ref_comp,ref_available;
    wire [7:0] ref_index;
    wire [15:0] ref_data;
    wire [10:0] orig_address0;
    wire [12:0] recon_address0;
    wire [6:0] rates_address0,syntax_address0,flags_address0,tree_address0;
    wire orig_ce0,recon_ce0,rates_ce0,syntax_ce0,flags_ce0,tree_we0;
    wire [7:0] tree_d0;
    wire result_valid,repair_required,repair_ready,out_valid,out_last;
    wire [63:0] bits,distortion;
    wire [31:0] out_data;
    cu_commit dut(.*);
    always #2 clk=!clk;

    logic [31:0] orig[0:1535], candidates[0:7679],gold[0:1535];
    logic [63:0] rates[0:84],syntax_cost[0:84],want_rate,want_ssd;
    logic [7:0] flags[0:84],decisions[0:84];
    logic [15:0] borders[0:258];
    logic [84:0] checked_nodes;
    logic [31:0] rng=32'h77edd311;
    bit stall,blocked;
    logic [32:0] held;
    int fd,edges,pixels,ticks,count,x,y,w,h,len,started,issued,compute,previous,waits;
    int out_count,repair_count;
    bit repair;
    always @(posedge clk) begin
        ticks++;
        if (ticks>30000000) $fatal(1,"timeout CTU=%0d",count);
        rng=rng^(rng<<13); rng=rng^(rng>>17); rng=rng^(rng<<5);
        if (orig_ce0) orig_q0<=orig[orig_address0];
        if (recon_ce0) recon_q0<=candidates[recon_address0];
        if (rates_ce0) rates_q0<=rates[rates_address0];
        if (syntax_ce0) syntax_q0<=syntax_cost[syntax_address0];
        if (flags_ce0) flags_q0<=flags[flags_address0];
        if (rst_n) begin
            if (error!==0) $fatal(1,"error CTU=%0d tick=%0d status=%d writes=%d",count,ticks,dut.status,dut.writes);
            if (tree_we0) begin
                if (tree_address0>=85 || checked_nodes[tree_address0] ||
                    tree_d0!==decisions[tree_address0])
                    $fatal(1,"CTU %0d node %d expected %h got %h",count,tree_address0,decisions[tree_address0],tree_d0);
                checked_nodes[tree_address0]=1;
            end
            if (blocked && (out_valid!==1 || held!=={out_last,out_data}))
                $fatal(1,"unstable output CTU=%0d",count);
            blocked=out_valid && !out_ready;
            held={out_last,out_data};
            if (blocked || (ref_valid && !ref_ready)) waits++;
            if (out_valid && out_ready) begin
                if (out_count>=len || out_data!==gold[out_count] || out_last!==(out_count==len-1))
                    $fatal(1,"CTU %0d word %d expected %h got %h",count,out_count,gold[out_count],out_data);
                if (!repair) $fdisplay(pixels,"%08h",out_data);
                out_count++;
            end
            if (repair_valid && repair_ready) repair_count++;
        end
    end
    task automatic process_ctu(input int ax,ay);
        if ($fscanf(fd,"%d %d %d %d %d %d %d %d %d",x,y,w,h,qp,estimated_bins,bin_limit,want_rate,want_ssd)!=9 ||
            ax!=x || ay!=y) $fatal(1,"CTU header");
        len=w*h*3/8;
        repair=estimated_bins>bin_limit;
        checked_nodes='0;
        waits=0; out_count=0; repair_count=0;
        for (int i=0;i<259;i++)
            if ($fscanf(fd,"%h",borders[i])!=1) $fatal(1,"border");
        for (int i=0;i<85;i++)
            if ($fscanf(fd,"%h %h %h %h",flags[i],rates[i],syntax_cost[i],decisions[i])!=4)
                $fatal(1,"node");
        for (int i=0;i<1536;i++)
            if ($fscanf(fd,"%h",orig[i])!=1) $fatal(1,"orig");
        for (int i=0;i<7680;i++)
            if ($fscanf(fd,"%h",candidates[i])!=1) $fatal(1,"candidate");
        for (int i=0;i<len;i++)
            if ($fscanf(fd,"%h",gold[i])!=1) $fatal(1,"gold");
        while (!ref_valid) @(negedge clk);
        started=ticks;
        if ({ctu_x,ctu_y,ctu_w,ctu_h}!=={x[11:0],y[11:0],w[6:0],h[6:0]})
            $fatal(1,"raster %0d",count);
        for (int i=0;i<259;) begin
            ref_ready=!stall || rng[2:0]!=0;
            if (ref_valid!==1 || ref_data!==borders[i] || ref_last!==(i==258))
                $fatal(1,"CTU %0d reference %0d expected %h got %h",count,i,borders[i],ref_data);
            if (ref_ready) begin
                $fdisplay(edges,"%04h",ref_data);
                i++;
            end
            @(negedge clk);
        end
        ref_ready=0;
        if (job_ready!==1) $fatal(1,"controller not ready");
        job_valid=1; issued=ticks;
        @(negedge clk);
        job_valid=0;
        while (!result_valid) @(negedge clk);
        compute=ticks-issued;
        if (bits!==want_rate || distortion!==want_ssd || repair_required!==repair || checked_nodes!=='1)
            $fatal(1,"CTU %0d RD expected %d/%d got %d/%d repair=%b nodes=%h",
                   count,want_rate,want_ssd,bits,distortion,repair_required,checked_nodes);
        while (!ctu_done) begin
            out_ready=!stall || (ticks-issued-compute>=512 && rng[1:0]!=0);
            if (repair && repair_count<len) begin
                repair_valid=1;
                repair_data=gold[repair_count];
                repair_last=repair_count==len-1;
            end else repair_valid=0;
            @(negedge clk);
        end
        out_ready=0; repair_valid=0;
        if (out_count!=len || repair_count!=(repair?len:0) || (stall && waits<510))
            $fatal(1,"bad totals %0d out=%0d repair=%0d blocked=%0d",count,out_count,repair_count,waits);
        $display("SEARCH %0d %0d %0d %0d %0d %0d %0d",x,y,repair,compute,ticks-started,
                 count?started-previous:0,waits);
        previous=started;
        count++;
        @(negedge clk);
        if (frame_done!==(ax+w==frame_width && ay+h==frame_height)) $fatal(1,"frame boundary");
    endtask
    initial begin
        stall=$test$plusargs("STALL");
        fd=$fopen("vectors.vec","r");
        edges=$fopen("rtl.refs","w");
        pixels=$fopen("rtl.pixels","w");
        if (!fd || !edges || !pixels || $fscanf(fd,"%d %d",frame_width,frame_height)!=2)
            $fatal(1,"invalid files");
        repeat(5) @(negedge clk);
        rst_n=1;
        @(negedge clk);
        if (!frame_ready) $fatal(1,"frame not ready");
        frame_valid=1;
        @(negedge clk);
        frame_valid=0;
        for (int ay=0;ay<frame_height;ay+=64)
            for (int ax=0;ax<frame_width;ax+=64) process_ctu(ax,ay);
        if (!count || $fscanf(fd,"%d",x)==1) $fatal(1,"invalid trace");
        $fclose(edges); $fclose(pixels);
        $display("PASS CU %0d",count);
        $finish;
    end
endmodule
