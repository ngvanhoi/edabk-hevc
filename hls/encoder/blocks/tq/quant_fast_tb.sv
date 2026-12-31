`timescale 1ns/1ps
module quant_fast_tb;
    bit clk, rst_n, cfg_valid, s_axis_tvalid, s_axis_tlast;
    always #2 clk=!clk;
    logic [2:0] cfg_log2_size, cfg_cbf_context;
    logic [1:0] cfg_component, cfg_scan;
    logic [5:0] cfg_effective_qp;
    logic cfg_sign_hiding, cfg_skip;
    logic [31:0] first_ctx, scan_data, group_data, price_data, s_axis_tdata;
    wire [31:0] abs_sum;
    wire [15:0] m_axis_tdata;
    wire [9:0] scan_addr;
    wire [5:0] group_addr;
    wire [8:0] price_addr;
    wire cfg_ready, s_axis_tready, m_axis_tvalid, m_axis_tlast, protocol_error;
    wire scan_en, group_en, price_en;
    integer fd, words, received, total, cycles, samples;
    integer scans[0:1023], groups[0:63], prices[0:511], tx[0:1023], gold[0:1023];
    wire m_axis_tready=cycles%7>1;
    logic [16:0] held;
    bit stalled;
    parallel_axis dut(.*);

    always @(posedge clk) begin
        cycles<=cycles+1;
        if (cycles>60000000 || protocol_error) $fatal(1,"timeout or protocol error");
        if (scan_en) scan_data<=scans[scan_addr];
        if (group_en) group_data<=groups[group_addr];
        if (price_en) price_data<=prices[price_addr];
        if (stalled && (m_axis_tvalid!==1 || {m_axis_tlast,m_axis_tdata}!==held))
            $fatal(1,"unstable stalled output");
        stalled<=m_axis_tvalid && !m_axis_tready;
        held<={m_axis_tlast,m_axis_tdata};
        if (m_axis_tvalid && m_axis_tready) begin
            if (received>=words || $signed(m_axis_tdata)!==gold[received] ||
                abs_sum!==total || m_axis_tlast!==(received==words-1))
                $fatal(1,"block log2=%0d qp=%0d idx=%0d got=%0d expected=%0d",
                       cfg_log2_size,cfg_effective_qp,received,$signed(m_axis_tdata),gold[received]);
            received++;
        end
    end

    initial begin
        fd=$fopen("quant.vec","r");
        if (!fd) $fatal(1,"missing quant.vec");
        cycles=0; samples=0;
        repeat (5) @(negedge clk);
        rst_n=1;
        for (int k=0;k<624;k++) begin
            if ($fscanf(fd,"%d %d %d %d %d %d %d %d %d",cfg_log2_size,cfg_component,
                        cfg_effective_qp,cfg_scan,first_ctx,cfg_cbf_context,cfg_sign_hiding,
                        cfg_skip,total)!=9) $fatal(1,"bad header");
            words=1<<(2*cfg_log2_size);
            for (int i=0;i<512;i++) if ($fscanf(fd,"%d",prices[i])!=1) $fatal(1,"rate");
            for (int i=0;i<words/16;i++) if ($fscanf(fd,"%d",groups[i])!=1) $fatal(1,"group");
            for (int i=0;i<words;i++)
                if ($fscanf(fd,"%d %d %d",scans[i],tx[i],gold[i])!=3) $fatal(1,"coefficient");
            received=0;
            while (!cfg_ready) @(negedge clk);
            cfg_valid=1; @(negedge clk); cfg_valid=0;
            for (int i=0;i<words;i++) begin
                if (cycles%11==0) begin s_axis_tvalid=0; @(negedge clk); end
                s_axis_tdata=tx[i]; s_axis_tlast=(i==words-1); s_axis_tvalid=1;
                while (!s_axis_tready) @(negedge clk);
                @(negedge clk);
            end
            s_axis_tvalid=0;
            while (!cfg_ready) @(negedge clk);
            if (received!=words) $fatal(1,"missing level");
            samples+=received;
        end
        if (samples!=212160) $fatal(1,"incomplete sweep");
        $display("PASS DirectParallel 624 blocks %0d levels cycles=%0d",samples,cycles);
        $finish;
    end
endmodule
