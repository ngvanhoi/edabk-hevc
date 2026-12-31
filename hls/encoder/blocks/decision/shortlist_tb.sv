`timescale 1ns/1ps
module shortlist_tb;
    bit clk,rst_n,request,accept;
    wire ready,valid,error;
    wire [17:0] modes,mpm;
    wire [1:0] count;
    logic [8:0] slot;
    logic [6:0] size;
    logic [5:0] qp;
    logic signed [6:0] left,above;
    logic [95:0] late_satd;
    logic [63:0] rate;
    logic [31:0] expected[0:2],wanted[0:2],words[0:4773];
    int fd,outfile,k,ticks,start_tick,requests,num_pu;
    wire table_we;
    wire [12:0] table_addr;
    wire [31:0] table_data;
    rmd_table dut(.*);
    always #2 clk=!clk;

`ifdef LIVE_PRE
    bit launch;
    wire done,ok,ce,we,y_ce0;
    wire [11:0] y_address0;
    logic [7:0] pixels[0:4095],y_q0;
    bit [4773:0] seen;
    assign table_we=ce && we;
    preanalysis pre(.ap_clk(clk),.ap_rst(!rst_n),.ap_start(launch),.ap_done(done),
        .ap_return(ok),.width(32'd64),.height(32'd64),.qp(32'd32),.y_ce0,.y_address0,.y_q0,
        .table_r_we0(we),.table_r_ce0(ce),.table_r_address0(table_addr),.table_r_d0(table_data));
    always @(posedge clk) begin
        if (y_ce0) y_q0<=pixels[y_address0];
        if (table_we) begin
            if (table_addr>=4774 || seen[table_addr] || words[table_addr]!==table_data)
                $fatal(1,"preanalysis word %d",table_addr);
            seen[table_addr]=1;
        end
    end
    task automatic load_table;
        int src;
        src=$fopen("src.yuv","rb");
        if (!src || $fread(pixels,src)!=4096) $fatal(1,"Y");
        $fclose(src);
        launch=1;
        @(negedge clk);
        launch=0;
        while (!done) @(negedge clk);
        if (ok!==1 || !(&seen)) $fatal(1,"short PreAnalysis");
        $display("LIVE PRE %0d",ticks-start_tick);
        @(negedge clk);
    endtask
`else
    bit enable;
    int idx;
    assign table_we=enable;
    assign table_addr=idx;
    assign table_data=words[idx];
    task automatic load_table;
        enable=1;
        for (idx=0;idx<4774;idx++) @(negedge clk);
        enable=0;
        @(negedge clk);
    endtask
`endif

    always @(posedge clk) begin
        ticks++;
        if (error!==0 && rst_n) $fatal(1,"RMD fault %0d slot %0d",requests,slot);
        if (ticks-start_tick>2000000) $fatal(1,"timeout %d",requests);
    end
    task automatic check_pu;
        logic [37:0] held;
        if ($fscanf(fd,"%d %d %d %d %d",left,above,qp,size,slot)!=5) $fatal(1,"PU");
        for (int i=0;i<3;i++)
            if ($fscanf(fd,"%d",late_satd[i*32+:32])!=1) $fatal(1,"SATD");
        if ($fscanf(fd,"%d %d %d %d %d %d",rate[31:0],rate[63:32],expected[0],expected[1],
                    expected[2],k)!=6 || k<2 || k>3) $fatal(1,"MPM");
        for (int i=0;i<k;i++) if ($fscanf(fd,"%d",wanted[i])!=1) $fatal(1,"mode");
        if (ready!==1) $fatal(1,"busy");
        start_tick=ticks;
        request=1;
        @(negedge clk);
        request=0;
        while (!valid) @(negedge clk);
        if (count!==k) $fatal(1,"count %d",requests);
        for (int i=0;i<3;i++) begin
            if (mpm[i*6+:6]!==expected[i] || (i<k && modes[i*6+:6]!==wanted[i]))
                $fatal(1,"PU %d slot %d index %d mode %d/%d MPM %d/%d",
                       requests,slot,i,modes[i*6+:6],wanted[i],mpm[i*6+:6],expected[i]);
            if (i<k) $fwrite(outfile,"%0d ",modes[i*6+:6]);
        end
        $fdisplay(outfile,"%0d",ticks-start_tick+1);
        held={count,mpm,modes};
        if (requests%13==0) repeat(7) begin
            @(negedge clk);
            if (valid!==1 || held!=={count,mpm,modes}) $fatal(1,"unstable PU");
        end
        accept=1;
        @(negedge clk);
        accept=0;
        requests++;
    endtask
    initial begin
        fd=$fopen("rmd.vec","r");
        outfile=$fopen("rtl.modes","w");
        if (!fd || !outfile) $fatal(1,"RMD files");
        repeat(5) @(negedge clk);
        rst_n=1;
        @(negedge clk);
        while ($fscanf(fd,"%d",num_pu)==1) begin
            start_tick=ticks;
            for (int i=0;i<4774;i++) if ($fscanf(fd,"%d",words[i])!=1) $fatal(1,"table");
            load_table();
            repeat(num_pu) check_pu();
        end
        $fclose(outfile);
        $display("PASS RMD %0d",requests);
        $finish;
    end
endmodule
