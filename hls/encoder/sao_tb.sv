`timescale 1ns/1ps
module sao_tb;
    bit clk, rst=1, start, legacy;
    always #2 clk=!clk;
    int w,h,kind,mask,fd,cycles,begin_at,reads,writes,tmp,group_start,extra_reads,elapsed;
    logic [7:0] src[0:4355],offs[0:31],pixels[0:4095],sq,oq;
    bit touched[0:4355],written[0:4095];
    wire [12:0] ra;
    wire [11:0] wa;
    wire [4:0] oa;
    wire rc,wc,we,oc,ok,done;
    wire [7:0] data;
`ifdef SAO_LEGACY
    sao dut(
`else
    sao_window dut(
`endif
        .ap_clk(clk),.ap_rst(rst),.ap_start(start),.ap_done(done),.ap_return(ok),
        .src_address0(ra),.src_ce0(rc),.src_q0(sq),.dst_address0(wa),.dst_ce0(wc),.dst_we0(we),
        .dst_d0(data),.w,.h,.type_r(kind),.offsets_address0(oa),.offsets_ce0(oc),.offsets_q0(oq),.mask);

    function automatic bit allowed(input int x,y);
        if (x>w+1 || y>h+1) return 0;
        if (x>=1 && x<=w && y>=1 && y<=h) return 1;
        if (kind==-1 || kind==4) return 0;
        if (y==0) return x==0 ? mask[4] : x==w+1 ? mask[5] : mask[2];
        if (y==h+1) return x==0 ? mask[6] : x==w+1 ? mask[7] : mask[3];
        return x==0 ? mask[0] : mask[1];
    endfunction
    always @(posedge clk) begin
        cycles++;
        if(cycles>20000000) $fatal(1,"timeout");
        if (oc) oq<=offs[oa];
        if (rc) begin
            if (^ra===1'bx || (!legacy && (ra>4355 || touched[ra] || !allowed(ra%66,ra/66))))
                $fatal(1,"invalid read w=%0d h=%0d type=%0d m=%0d addr=%0d",w,h,kind,mask,ra);
            if (ra>4355 || touched[ra]) extra_reads++;
            else touched[ra]=1;
            reads++;
            sq<=src[ra];
        end
        if (wc && we) begin
            if (^wa===1'bx || wa%64>=w || wa/64>=h || written[wa]) $fatal(1,"invalid write");
            pixels[wa]<=data;
            written[wa]=1;
            writes++;
        end
    end
    initial begin
        legacy=$test$plusargs("LEGACY");
        fd=$fopen("sao.vec","r");
        repeat(6) @(negedge clk);
        rst=0;
        for (int k=0;k<252;k++) begin
            if ($fscanf(fd,"%d %d %d %d",w,h,kind,mask)!=4) $fatal(1,"header");
            for (int j=0;j<4356;j++) begin
                if ($fscanf(fd,"%d",src[j])!=1) $fatal(1,"source");
                touched[j]=0;
                if(j<4096) written[j]=0;
            end
            for (int j=0;j<32;j++) if ($fscanf(fd,"%d",offs[j])!=1) $fatal(1,"offset");
            reads=0;
            extra_reads=0;
            writes=0;
            begin_at=cycles;
            if(k%3==0) group_start=begin_at;
            start=1;
            @(negedge clk);
            start=0;
            while(!done) @(negedge clk);
            if(ok!==1) $fatal(1,"status");
            elapsed=cycles-begin_at;
            if(k<72 && k%3==2) $display("YUV %0d %0d %0d",kind,mask,cycles-group_start);
            // The final store can coincide with the rising edge of ap_done.
            @(negedge clk);
            if(writes!=w*h || reads<w*h) $fatal(1,"accesses read=%d write=%d",reads,writes);
            $display("SAO %0d %0d %0d %0d %0d %0d %0d %0d %0d",k,w,h,kind,mask,reads,writes,elapsed,extra_reads);
            for(int j=0;j<w*h;j++) begin
                if($fscanf(fd,"%d",tmp)!=1 || pixels[(j/w)*64+j%w]!==tmp[7:0])
                    $fatal(1,"SAO output case %0d sample %0d",k,j);
            end
        end
        $display("PASS SAO 252");
        $finish;
    end
endmodule
