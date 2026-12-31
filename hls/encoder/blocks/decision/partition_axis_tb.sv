`timescale 1ns/1ps
module partition_axis_tb;
    `include "dimensions.svh"
    bit clk, rst_n, s_axis_tvalid, s_axis_tlast, m_axis_tready;
    logic [191:0] s_axis_tdata, packets [0:WORDS-1];
    logic [160:0] golden [0:TUS-1], held;
    wire s_axis_tready, m_axis_tvalid, m_axis_tlast, packet_error;
    wire [159:0] m_axis_tdata;
    partition_axis dut(.*);
    always #2 clk = !clk;

    bit measure, stall, frozen;
    int cycle, sent, seen, errors, waits, blocked, blocked_ctu, completed;
    int starts [0:WORDS/85-1];
    always @(posedge clk) begin
        cycle++;
        if (cycle>7000000) $fatal(1,"timeout %0d %0d",sent,seen);
        if (!rst_n) frozen=0;
        else begin
            if (packet_error) errors++;
            if (frozen && (m_axis_tvalid!==1 || {m_axis_tlast,m_axis_tdata}!==held))
                $fatal(1,"unstable output under backpressure");
            frozen=m_axis_tvalid && !m_axis_tready;
            held={m_axis_tlast,m_axis_tdata};
            if (measure) begin
                if (packet_error || (^({m_axis_tvalid,s_axis_tready,packet_error})===1'bx))
                    $fatal(1,"protocol error");
                if (s_axis_tvalid && !s_axis_tready) waits++;
                if (s_axis_tvalid && s_axis_tready) begin
                    if (sent%85==0) starts[sent/85]=cycle;
                    sent++;
                end
                if (frozen) begin
                    blocked++;
                    blocked_ctu++;
                end
                if (m_axis_tvalid && m_axis_tready) begin
                    if (seen>=TUS || held!==golden[seen])
                        $fatal(1,"word %0d at %0d expected %h got %h",seen,cycle,golden[seen],held);
                    seen++;
                    if (m_axis_tlast) begin
                        $display("CTU %0d %0d %0d",starts[completed],cycle,blocked_ctu);
                        completed++;
                        blocked_ctu=0;
                    end
                end
            end
        end
    end

    task automatic reset_dut;
        rst_n=0;
        s_axis_tvalid=0;
        repeat(5) @(negedge clk);
        rst_n=1;
    endtask
    task automatic send_packet(input int size, input bit bad, input bit finish_packet);
        for (int k=0;k<size;k++) begin
            s_axis_tdata=packets[k%85];
            if (bad && k==0) s_axis_tdata[181:176]=63;
            s_axis_tvalid=1;
            s_axis_tlast=finish_packet && k==size-1;
            do @(posedge clk); while (!s_axis_tready);
            @(negedge clk);
        end
        s_axis_tvalid=0;
    endtask

    initial begin
        $readmemh("input.mem",packets);
        $readmemh("expected.mem",golden);
        stall=$test$plusargs("STALL");
        reset_dut();
        send_packet(23,0,0);
        reset_dut();
        send_packet(5,0,1);
        send_packet(87,0,1);
        send_packet(85,1,1);
        repeat(3) @(negedge clk);
        if (errors!=3 || m_axis_tvalid) $fatal(1,"bad packet recovery");
        send_packet(85,0,1);
        repeat(100) @(negedge clk);
        reset_dut();
        send_packet(85,0,1);
        while(!m_axis_tvalid) @(negedge clk);
        if ({m_axis_tlast,m_axis_tdata}!==golden[0]) $fatal(1,"first result");
        repeat(150) @(negedge clk);
        reset_dut();
        measure=1;
        while (seen<TUS) begin
            if (sent<WORDS) begin
                s_axis_tvalid=1;
                s_axis_tdata=packets[sent];
                s_axis_tlast=(sent%85==84);
            end else s_axis_tvalid=0;
            m_axis_tready=!stall || (cycle%7>1 && cycle%1024>=180);
            @(negedge clk);
        end
        m_axis_tready=1;
        repeat(128) @(negedge clk);
        if (sent!=WORDS || completed!=WORDS/85 || !waits || errors!=3 || !s_axis_tready)
            $fatal(1,"incomplete replay");
        $display("PASS AXIS %0d TUs wait=%0d blocked=%0d",seen,waits,blocked);
        $finish;
    end
endmodule
