`timescale 1ns/1ps
module pre_tb;
    bit ap_clk, ap_start;
    bit ap_rst=1;
    always #2 ap_clk=!ap_clk;
    wire ap_done,ap_ready,ap_return,y_ce0,table_r_we0,table_r_ce0;
    wire [11:0] y_address0;
    wire [12:0] table_r_address0;
    wire [31:0] table_r_d0;
    logic [7:0] y_q0,src[0:4095];
    logic [31:0] expected[0:4773];
    bit seen[0:4773];
    integer width,height,qp,fd,writes,cycles;
    integer tick=0, previous=0;
    preanalysis dut(.ap_clk,.ap_start,.ap_rst,.ap_return,.ap_done,.ap_ready,.width,.height,.qp,
        .y_ce0,.y_address0,.y_q0,.table_r_we0,.table_r_ce0,.table_r_address0,.table_r_d0);
    always @(posedge ap_clk) begin
        tick++;
        if (ap_start) begin
            if (previous!=0) $display("START_INTERVAL %0d",tick-previous);
            previous=tick;
        end
        cycles++;
        if(cycles>15000000) $fatal(1,"timeout");
        if(y_ce0) y_q0<=src[y_address0];
        if(table_r_ce0 && table_r_we0) begin
            if(table_r_address0>4773 || seen[table_r_address0] || table_r_d0!==expected[table_r_address0])
                $fatal(1,"word %d got %d expected %d",table_r_address0,table_r_d0,expected[table_r_address0]);
            seen[table_r_address0]=1;
            writes++;
        end
    end
    initial begin
        fd=$fopen("pre.vec","r");
        repeat(5) @(negedge ap_clk);
        ap_rst=0;
        for(int k=0;k<($test$plusargs("INTERVAL") ? 5 : 4);k++) begin
            if($fscanf(fd,"%d %d %d",width,height,qp)!=3) $fatal(1,"header");
            for(int i=0;i<4096;i++) if($fscanf(fd,"%d",src[i])!=1) $fatal(1,"src");
            for(int i=0;i<4774;i++) begin
                if($fscanf(fd,"%d",expected[i])!=1) $fatal(1,"table");
                seen[i]=0;
            end
            cycles=0; writes=0; ap_start=1;
            @(negedge ap_clk); ap_start=0;
            while(!ap_done) @(negedge ap_clk);
            if(writes!=4774 || ap_return!==1'b1 || ap_ready!==1'b1) $fatal(1,"incomplete %d",writes);
            $display("PASS CTU %d x %d cycles %d",width,height,cycles);
            @(negedge ap_clk);
        end
        $finish;
    end
endmodule
