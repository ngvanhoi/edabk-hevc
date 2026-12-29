`timescale 1ns/1ps
module tu_tile_tb;
    bit clk, rst_n, dual_enable, s_axis_tvalid, s_axis_tlast, m_axis_tready;
    logic [79:0] s_axis_tdata;
    wire s_axis_tready, m_axis_tvalid, m_axis_tlast, loading, paired_start, error;
    wire [55:0] m_axis_tdata;
    wire [1:0] running, occupied, finished;
    tu_tile dut(.*);
    always #2 clk=!clk;
    int fd, ref_fd, out_fd, tus, words, samples, seen, received, sent, ctu, size;
    int ticks, in_wait, out_wait, busy0, busy1, both, pairs, loads, full, early;
    int first_in, first_out, max_wait, burst, watermark;
    logic [56:0] expected, held;
    logic [31:0] rng=32'h12345678;
    bit stress, measure, frozen;

    always @(posedge clk) begin
        if (!rst_n) frozen=0;
        else begin
            if (frozen && (m_axis_tvalid!==1 || {m_axis_tlast,m_axis_tdata}!==held))
                $fatal(1,"unstable result at %0d",ticks);
            frozen=m_axis_tvalid && !m_axis_tready;
            held={m_axis_tlast,m_axis_tdata};
        end
        if (measure) begin
            ticks++;
            if (ticks>50000000 || error!==0 || ^{s_axis_tready,m_axis_tvalid}===1'bx)
                $fatal(1,"protocol or timeout %0d word %0d",ticks,sent);
            if (s_axis_tvalid && !s_axis_tready) in_wait++;
            if (s_axis_tvalid && s_axis_tready) begin
                if (ctu) $display("CTU_START tick=%0d",ticks);
                if (!sent) first_in=ticks;
                sent++;
            end
            if (loading) loads++;
            if (running[0]) busy0++;
            if (running[1]) busy1++;
            if (&running) both++;
            if (paired_start) pairs++;
            if (&occupied) full++;
            if (finished[!dut.head] && running[dut.head]) early++;
            if (occupied!=0 && !watermark) watermark=1;
            if (&occupied) watermark=2;
            if (frozen) begin
                out_wait++;
                burst++;
                if (burst>max_wait) max_wait=burst;
            end else burst=0;
            if (m_axis_tvalid && m_axis_tready) begin
                if (!received) first_out=ticks;
                if ($fscanf(ref_fd,"%d %h",size,expected)!=2 || held!==expected)
                    $fatal(1,"trial %0d sample %0d expected %h got %h",seen,received,expected,held);
                if (size) $fdisplay(out_fd,"%0d %0d",size,m_axis_tdata[55:24]);
                $fdisplay(out_fd,"%0d %0d",$signed(m_axis_tdata[23:8]),m_axis_tdata[7:0]);
                received++;
                if (m_axis_tlast) seen++;
            end
        end
    end

    task automatic reset_tile;
        rst_n=0;
        s_axis_tvalid=0;
        repeat(8) @(negedge clk);
        rst_n=1;
    endtask
    task automatic read_word;
        if ($fscanf(fd,"%d %d %h",ctu,s_axis_tlast,s_axis_tdata)!=3) $fatal(1,"short input");
        s_axis_tvalid=1;
    endtask
    task automatic open_input;
        fd=$fopen("tu_tile.vec","r");
        if (!fd || $fscanf(fd,"%d %d %d",tus,words,samples)!=3 || tus<1) $fatal(1,"bad input");
    endtask

    initial begin
        int extra;
        dual_enable=!$test$plusargs("SERIAL");
        stress=$test$plusargs("STRESS");
        reset_tile();
        if (stress) begin
            // No stale price reuse after reset. Framing faults are sticky.
            s_axis_tdata=4;
            s_axis_tvalid=1;
            repeat(4) @(negedge clk);
            if (error!==1) $fatal(1,"missing price table accepted");
            reset_tile();
            open_input();
            read_word();
            @(negedge clk);
            read_word();
            s_axis_tlast=1;
            @(negedge clk);
            s_axis_tvalid=0;
            repeat(4) @(negedge clk);
            if (error!==1) $fatal(1,"short packet accepted");
            $fclose(fd);
            reset_tile();
            open_input();
            do begin
                read_word();
                do @(posedge clk); while (!s_axis_tready);
                @(negedge clk);
            end while (!s_axis_tlast);
            s_axis_tvalid=0;
            $fclose(fd);
            while (!m_axis_tvalid) @(negedge clk);
            repeat(200) @(negedge clk);
            reset_tile();
        end
        open_input();
        ref_fd=$fopen("tu_tile.expected","r");
        out_fd=$fopen("trial.out","w");
        if (!ref_fd || !out_fd) $fatal(1,"missing files");
        measure=1;
        while (seen<tus) begin
            if (!s_axis_tvalid && sent<words && (!stress || rng[3:0]!=0)) read_word();
            m_axis_tready=!stress || (ticks%2048>=512 && rng[1:0]!=0);
            @(posedge clk);
            if (s_axis_tready && s_axis_tvalid) begin
                @(negedge clk);
                s_axis_tvalid=0;
            end else @(negedge clk);
            rng=rng^(rng<<13);
            rng=rng^(rng>>17);
            rng=rng^(rng<<5);
        end
        if (seen!=tus || received!=samples || sent!=words || $fscanf(ref_fd,"%d",extra)==1 ||
            (!dual_enable && (both || pairs)) || (stress && max_wait<128))
            $fatal(1,"bad accounting");
        $display("RESULT cycles=%0d first=%0d load=%0d busy0=%0d busy1=%0d both=%0d pairs=%0d full=%0d peak=%0d input_wait=%0d output_wait=%0d max_wait=%0d early=%0d",
                 ticks-first_in+1,first_out-first_in+1,loads,busy0,busy1,both,pairs,full,watermark,in_wait,out_wait,max_wait,early);
        measure=0;
        m_axis_tready=1;
        repeat(128) begin
            @(negedge clk);
            if (m_axis_tvalid || error) $fatal(1,"extra result");
        end
        if (occupied!=0 || running!=0) $fatal(1,"not drained");
        $fclose(out_fd);
        $display("PASS TILE %0d TU %0d samples",tus,samples);
        $finish;
    end
    initial begin
        #500000000;
        $fatal(1,"timeout");
    end
endmodule
