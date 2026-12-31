`timescale 1ns/1ps
module dma_tb;
    bit clk,rst_n;
    always #2 clk=!clk;
    bit aw,wv,ar;
    logic [6:0] reg_addr;
    logic [31:0] reg_data;
    wire awr,wr,bv,arr,rv;
    wire [31:0] data;
    wire [11:0] ta;
    wire te,tw;
    logic [7:0] tq,tile[0:4095],mem[0:16383];
    wire [7:0] td;
    wire mav,mrv,mwv,mlast,mbr,mrr;
    wire [63:0] ma,mra;
    wire [7:0] len,rlen;
    wire [2:0] wsize,rsize;
    wire [31:0] wd;
    wire [3:0] strobe;
    bit pending,reading,reply;
    bit clear_status;
    bit [1:0] fault;
    wire read_error,write_error;
    wire [31:0] read_beats,write_bytes,write_wait;
    wire [1:0] rresp=fault[0] ? 2'b10 : 2'b00;
    wire [1:0] bresp=fault[1] ? 2'b11 : 2'b00;
    dma_status monitor(.clk,.rst_n,.clear(clear_status),.rvalid(reading),.rready(mrr),
        .bvalid(reply),.bready(mbr),.wvalid(mwv),.wready,.rresp,.bresp,.wstrb(strobe),
        .read_error,.write_error,.read_beats,.write_bytes,.write_wait);
    int wc,rc,wa,ra,cycles,transactions;
    wire accept=!pending && !reply && cycles%3!=0;
    wire racc=!reading && cycles%4!=0;
    wire wready=pending && cycles%5!=0;
    wire [31:0] rd={mem[ra+3],mem[ra+2],mem[ra+1],mem[ra]};
    transfer dut(.ap_clk(clk),.ap_rst_n(rst_n),
        .s_axi_ctrl_AWVALID(aw),.s_axi_ctrl_AWREADY(awr),.s_axi_ctrl_AWADDR(reg_addr),
        .s_axi_ctrl_WVALID(wv),.s_axi_ctrl_WREADY(wr),.s_axi_ctrl_WDATA(reg_data),
        .s_axi_ctrl_WSTRB(4'hf),.s_axi_ctrl_BREADY(1'b1),.s_axi_ctrl_BVALID(bv),
        .s_axi_ctrl_ARVALID(ar),.s_axi_ctrl_ARREADY(arr),.s_axi_ctrl_ARADDR(reg_addr),
        .s_axi_ctrl_RREADY(1'b1),.s_axi_ctrl_RVALID(rv),.s_axi_ctrl_RDATA(data),
        .tile_address0(ta),.tile_ce0(te),.tile_we0(tw),.tile_q0(tq),.tile_d0(td),
        .m_axi_mem_AWVALID(mav),.m_axi_mem_AWADDR(ma),.m_axi_mem_AWREADY(accept),
        .m_axi_mem_AWLEN(len),.m_axi_mem_AWSIZE(wsize),
        .m_axi_mem_WDATA(wd),.m_axi_mem_WSTRB(strobe),.m_axi_mem_WLAST(mlast),
        .m_axi_mem_WVALID(mwv),.m_axi_mem_WREADY(wready),
        .m_axi_mem_BREADY(mbr),.m_axi_mem_BVALID(reply),.m_axi_mem_BRESP(bresp),
        .m_axi_mem_BID(1'b0),.m_axi_mem_BUSER(1'b0),
        .m_axi_mem_ARVALID(mrv),.m_axi_mem_ARADDR(mra),.m_axi_mem_ARREADY(racc),
        .m_axi_mem_ARLEN(rlen),.m_axi_mem_ARSIZE(rsize),
        .m_axi_mem_RREADY(mrr),.m_axi_mem_RVALID(reading),.m_axi_mem_RLAST(rc==0),
        .m_axi_mem_RDATA(rd),.m_axi_mem_RRESP(rresp),.m_axi_mem_RID(1'b0),.m_axi_mem_RUSER(1'b0));
    always @(posedge clk) begin
        cycles<=cycles+1;
        if(cycles>1000000) $fatal(1,"timeout");
        if(te) begin tq<=tile[ta]; if(tw) tile[ta]<=td; end
        if(mrv && racc) begin
            if(rsize!=2 || mra>=16384 || (mra[11:0]&4092)+4*(rlen+1)>4096) $fatal(1,"read burst");
            reading<=1; ra<=mra[15:0]&65532; rc<=rlen; transactions<=transactions+1;
        end
        if(reading && mrr) begin
            if(rc==0) reading<=0;
            else begin rc<=rc-1; ra<=ra+4; end
        end
        if(mav && accept) begin
            if(wsize!=2 || ma>=16384 || (ma[11:0]&4092)+4*(len+1)>4096) $fatal(1,"write burst");
            pending<=1; wa<=ma[15:0]&65532; wc<=len; transactions<=transactions+1;
        end
        if(mwv && wready) begin
            if(mlast!==(wc==0)) $fatal(1,"WLAST");
            for(int j=0;j<4;j++) if(strobe[j]) mem[wa+j]<=wd[8*j+:8];
            if(!wc) begin pending<=0; reply<=1; end
            else begin wc<=wc-1; wa<=wa+4; end
        end
        if(reply && mbr) reply<=0;
    end
    task automatic put(input int a,input int d);
        reg_addr=a; reg_data=d; aw=1;
        do @(posedge clk); while(!awr);
        @(negedge clk); aw=0; wv=1;
        do @(posedge clk); while(!wr);
        @(negedge clk); wv=0;
        do @(posedge clk); while(!bv);
        @(negedge clk);
    endtask
    task automatic get(input int a,output int d);
        reg_addr=a; ar=1;
        do @(posedge clk); while(!arr);
        @(negedge clk); ar=0;
        do @(posedge clk); while(!rv);
        d=data; @(negedge clk);
    endtask
    task automatic go(input int base,input int capacity,input int dir,input int valid,
                      input int stride=73,input int width=61,input int height=64);
        int d;
        put('h18,base); put('h1c,0); put('h24,capacity); put('h2c,stride);
        put('h34,width); put('h3c,height); put('h44,dir); put(0,1);
        do get(0,d); while(!(d&2));
        get('h10,d);
        if(d!==valid) $fatal(1,"status");
    endtask
    task automatic reset_status;
        clear_status=1;
        @(negedge clk);
        clear_status=0;
    endtask
    task automatic plane(input int frame_id,input int component);
        int w,h,s,nx,ny,off,span;
        w=component==0 ? 96 : 48;
        h=component==0 ? 72 : 36;
        s=w+7;
        reset_status();
        for (int i=0;i<8192;i++) begin
            mem[i]=i*17+frame_id*79+component*51;
            mem[8192+i]=8'hcc;
        end
        for (int y=0;y<h;y+=64) for (int x=0;x<w;x+=64) begin
            nx=w-x>64 ? 64 : w-x;
            ny=h-y>64 ? 64 : h-y;
            off=3+y*s+x;
            span=(ny-1)*s+nx;
            go(off,span,0,1,s,nx,ny);
            for (int j=0;j<ny;j++) for (int i=0;i<nx;i++)
                if (tile[64*j+i]!==mem[off+j*s+i]) $fatal(1,"read mismatch");
            go(8192+off,span,1,1,s,nx,ny);
        end
        for (int i=0;i<8192;i++)
            if (mem[8192+i]!==((i>=3 && i<3+h*s && (i-3)%s<w) ? mem[i] : 8'hcc))
                $fatal(1,"DDR guard or data mismatch %0d",i);
        if (read_error || write_error || write_bytes!==w*h || !read_beats || !write_wait)
            $fatal(1,"DMA counters");
        $display("PLANE frame=%0d component=%0d bytes=%0d read_beats=%0d write_wait=%0d",
                 frame_id,component,write_bytes,read_beats,write_wait);
    endtask
    initial begin
        int prior;
        for(int i=0;i<16384;i++) mem[i]=i<8192 ? i*17+5 : 8'hcc;
        repeat(10) @(negedge clk); rst_n=1;
        repeat(4) @(negedge clk);
        go(4080,4660,0,1);
        for(int y=0;y<64;y++) for(int x=0;x<61;x++)
            if(tile[64*y+x]!==mem[4080+y*73+x]) $fatal(1,"read %d %d",x,y);
        go(9216,4660,1,1);
        for(int y=0;y<64;y++) for(int x=0;x<73;x++)
            if(mem[9216+y*73+x] !== (x<61 ? tile[y*64+x] : 8'hcc)) $fatal(1,"write %d %d",x,y);
        prior=transactions;
        go(9216,4659,1,0);
        if(transactions!=prior) $fatal(1,"overflow");
        if ($test$plusargs("FRAMES")) begin
            reset_status();
            fault=1;
            go(4080,4660,0,1);
            if (!read_error || write_error) $fatal(1,"RRESP");
            reset_status();
            fault=2;
            go(9216,4660,1,1);
            if (read_error || !write_error) $fatal(1,"BRESP");
            fault=0;
            for(int frame_id=0;frame_id<2;frame_id++)
                for(int component=0;component<3;component++) plane(frame_id,component);
            $display("PASS two frames 20736 bytes and both AXI response errors");
        end
        $display("PASS AXI DDR read write stride overflow");
        $finish;
    end
endmodule
