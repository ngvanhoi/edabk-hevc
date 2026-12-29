`timescale 1ns/1ps
module filter_tb;
    bit clk,db,sa;
    bit rst=1;
    always #2 clk=!clk;
    logic [7:0] win[0:31],gold[0:31],src[0:4355],offs[0:31],out[0:4095],wd,sd,od;
    wire [4:0] wa,oa;
    wire [12:0] ra;
    wire [11:0] da;
    wire [7:0] value,filtered;
    wire wc,we,rc,oc,dc,de,d_done,s_done,db_ok,sa_ok;
    integer qp,comp,kind,mask,fd,tmp;
    deblock d(.ap_clk(clk),.ap_rst(rst),.ap_start(db),.ap_done(d_done),.ap_return(db_ok),
        .window_address0(wa),.window_ce0(wc),.window_we0(we),.window_q0(wd),.window_d0(value),
        .p(qp),.q(qp),.component_r(comp),.chromaOffset(0),.beta(0),.tc(0),.disableP(1'b0),.disableQ(1'b0));
    sao_window s(.ap_clk(clk),.ap_rst(rst),.ap_start(sa),.ap_done(s_done),.ap_return(sa_ok),
        .src_address0(ra),.src_ce0(rc),.src_q0(sd),.dst_address0(da),.dst_ce0(dc),.dst_we0(de),
        .dst_d0(filtered),.w(16),.h(8),.type_r(kind),.offsets_address0(oa),.offsets_ce0(oc),.offsets_q0(od),.mask);
    always @(posedge clk) begin
        if(wc) begin wd<=win[wa]; if(we) win[wa]<=value; end
        if(rc) sd<=src[ra];
        if(oc) od<=offs[oa];
        if(dc && de) out[da]<=filtered;
    end
    initial begin
        fd=$fopen("filters.vec","r");
        repeat(4) @(negedge clk);
        rst=0;
        for(int k=0;k<156;k++) begin
            if($fscanf(fd,"%d %d",qp,comp)!=2) $fatal(1,"db header");
            for(int i=0;i<32;i++) if($fscanf(fd,"%d",win[i])!=1) $fatal(1,"db");
            for(int i=0;i<32;i++) if($fscanf(fd,"%d",gold[i])!=1) $fatal(1,"gold");
            db=1; @(negedge clk); db=0;
            while(!d_done) @(negedge clk);
            if(!db_ok) $fatal(1,"db status");
            @(negedge clk);
            for(int i=0;i<32;i++) if(win[i]!==gold[i]) $fatal(1,"DBF %d %d",k,i);
        end
        for(int k=0;k<24;k++) begin
            if($fscanf(fd,"%d %d",kind,mask)!=2) $fatal(1,"sa header");
            for(int i=0;i<4356;i++) if($fscanf(fd,"%d",src[i])!=1) $fatal(1,"src");
            for(int i=0;i<32;i++) if($fscanf(fd,"%d",offs[i])!=1) $fatal(1,"offset");
            sa=1; @(negedge clk); sa=0;
            while(!s_done) @(negedge clk);
            if(!sa_ok) $fatal(1,"sa status");
            @(negedge clk);
            for(int i=0;i<128;i++) begin
                if($fscanf(fd,"%d",tmp)!=1) $fatal(1,"expected");
                if(out[(i/16)*64+i%16]!==tmp[7:0]) $fatal(1,"SAO %d %d",k,i);
            end
        end
        $display("PASS 156 DBF and 24 SAO");
        $finish;
    end
    initial begin #100000000; $fatal(1,"timeout"); end
endmodule
