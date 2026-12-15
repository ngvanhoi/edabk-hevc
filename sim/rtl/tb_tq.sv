`timescale 1ns/1ps
module tb_tq;
    logic clk=0, rst_n=0;
    always #5 clk=!clk;
    `include "ready_pattern.svh"
    logic cfg_valid=0, cfg_ready, error;
    integer log_size, comp, qp, effective, scan, cbf, sdh, skip, rotate, dst, expected_sum;
    logic signed [15:0] source_data, level_data, residual_data;
    logic source_valid=0, source_ready, source_last=0;
    logic level_valid, level_last, residual_valid, residual_last;
    logic [31:0] abs_sum;
    integer count, levels, residuals, cases=0, begin_cycle, first_level;
    integer min_cycles [2:5], max_cycles [2:5], first_cycles [2:5];
    longint samples=0, total_cycles=0;
    longint cycles_by_size [2:5];
    integer replay_fd=0, replay_cases=0;
    logic signed [15:0] rtl_q [0:1023], rtl_r [0:1023];
    logic [31:0] rtl_sum;
    logic [15:0] inputs [0:1023], expected_q [0:1023], expected_r [0:1023];
    logic [48:0] held_q;
    logic [16:0] held_r;
    logic stalled_q=0, stalled_r=0;
    // In particular, hold the last level for longer than an inverse skip TU.
    wire level_ready = seed==0 || (random_state[6] && (!level_last || cycle%173==0));
    hevc_tq_top dut (
        .clk, .rst_n, .cfg_valid, .cfg_ready, .cfg_log2_size(log_size[2:0]),
        .cfg_dst(dst[0]), .cfg_skip(skip[0]), .cfg_rotate(rotate[0]),
        .cfg_component(comp[1:0]), .cfg_scan(scan[1:0]), .cfg_qp(qp[5:0]),
        .cfg_effective_qp(effective[5:0]), .cfg_cbf_context(cbf[2:0]), .cfg_sign_hiding(sdh[0]),
        .s_axis_tdata(source_data), .s_axis_tvalid(source_valid), .s_axis_tready(source_ready),
        .s_axis_tlast(source_last), .m_level_tdata(level_data), .m_level_tvalid(level_valid),
        .m_level_tready(level_ready), .m_level_tlast(level_last), .m_residual_tdata(residual_data),
        .m_residual_tvalid(residual_valid), .m_residual_tready(ready_pattern),
        .m_residual_tlast(residual_last), .abs_sum, .protocol_error(error)
    );

    always @(posedge clk) if (rst_n) begin
        if (error) $fatal(1,"TQ protocol error");
        if (stalled_q && (!level_valid || {abs_sum,level_last,level_data} !== held_q))
            $fatal(1,"TQ level changed while stalled");
        if (stalled_r && (!residual_valid || {residual_last,residual_data} !== held_r))
            $fatal(1,"TQ residual changed while stalled");
        stalled_q=level_valid && !level_ready;
        stalled_r=residual_valid && !ready_pattern;
        held_q={abs_sum,level_last,level_data};
        held_r={residual_last,residual_data};
        if (level_valid && level_ready) begin
            if (levels>=count || level_last !== (levels==count-1) ||
                level_data !== expected_q[levels] || abs_sum !== 32'(expected_sum))
                $fatal(1,"TQ level mismatch TU=%0d QP=%0d pos=%0d got=%h expected=%h",
                       cases,qp,levels,level_data,expected_q[levels]);
            if (levels==0) first_level=cycle;
            if (replay_fd!=0) begin
                rtl_q[levels]=level_data;
                rtl_sum=abs_sum;
            end
            levels++;
        end
        if (residual_valid && ready_pattern) begin
            if (residuals>=count || residual_last !== (residuals==count-1) ||
                residual_data !== expected_r[residuals])
                $fatal(1,"TQ residual mismatch TU=%0d QP=%0d pos=%0d got=%h expected=%h",
                       cases,qp,residuals,residual_data,expected_r[residuals]);
            if (replay_fd!=0) rtl_r[residuals]=residual_data;
            residuals++;
        end
    end

    initial begin
        integer fd, elapsed;
        integer read_size, read_comp, read_qp, read_effective, read_scan, read_cbf;
        integer read_sdh, read_skip, read_rotate, read_dst;
        for (integer k=2;k<=5;k++) begin
            min_cycles[k]=1000000; max_cycles[k]=0; first_cycles[k]=0;
            cycles_by_size[k]=0;
        end
        if ($test$plusargs("REPLAY")) begin
            if (!$value$plusargs("TUS=%d",replay_cases) || replay_cases<=0)
                $fatal(1,"Missing expected TU count");
            replay_fd=$fopen("rtl.tq","w");
            if (replay_fd==0) $fatal(1,"Cannot write RTL TU outputs");
        end
        fd=$fopen("tq.vec","r");
        if (fd==0) $fatal(1,"Missing tq.vec");
        repeat (3) @(negedge clk);
        rst_n=1;
        while ($fscanf(fd,"%d %d %d %d %d %d %d %d %d %d %d",
                       read_size,read_comp,read_qp,read_effective,read_scan,read_cbf,
                       read_sdh,read_skip,read_rotate,read_dst,expected_sum)==11) begin
            // Explicit port assignments also trigger combinational validation
            // on simulators which do not track side effects of $fscanf.
            log_size=read_size; comp=read_comp; qp=read_qp; effective=read_effective;
            scan=read_scan; cbf=read_cbf; sdh=read_sdh;
            skip=read_skip; rotate=read_rotate; dst=read_dst;
            count=1 << (2*log_size); levels=0; residuals=0;
            for (integer i=0;i<count;i++)
                if ($fscanf(fd,"%h %h %h",inputs[i],expected_q[i],expected_r[i])!=3)
                    $fatal(1,"Truncated TQ vector");
            @(negedge clk);
            cfg_valid=1;
            do @(posedge clk); while (!cfg_ready);
            begin_cycle=cycle;
            @(negedge clk);
            cfg_valid=0;
            for (integer i=0;i<count;i++) begin
                if (seed!=0 && random_state[2:1]==0) begin source_valid=0; @(negedge clk); end
                source_valid=1; source_data=inputs[i]; source_last=(i==count-1);
                do @(posedge clk); while (!source_ready);
                @(negedge clk);
            end
            source_valid=0;
            wait (levels==count && residuals==count);
            // The next configuration can transfer on the following rising
            // edge. Sample cycle before the falling-edge counter update.
            elapsed=cycle+1-begin_cycle;
            @(negedge clk);
            total_cycles+=longint'(elapsed);
            cycles_by_size[log_size]+=longint'(elapsed);
            if (replay_fd!=0) begin
                $fdisplay(replay_fd,"%0d %0d",count,rtl_sum);
                for (integer i=0;i<count;i++)
                    $fdisplay(replay_fd,"%0d %0d",$signed(rtl_q[i]),$signed(rtl_r[i]));
            end
            if (!cfg_ready) $fatal(1,"TQ failed to release configuration");
            if (seed==0 && skip==0 && dst==0) begin
                if (elapsed<min_cycles[log_size]) min_cycles[log_size]=elapsed;
                if (elapsed>max_cycles[log_size]) max_cycles[log_size]=elapsed;
                if (first_level-begin_cycle>first_cycles[log_size]) first_cycles[log_size]=first_level-begin_cycle;
            end
            cases++; samples+=longint'(count);
        end
        if (replay_fd!=0) $fclose(replay_fd);
        if (cases!=(replay_fd!=0 ? replay_cases : 676)) $fatal(1,"Incomplete TQ sweep");
        if (seed==0 && replay_fd==0)
            for (integer k=2;k<=5;k++)
                $display("DCT N=%0d TQ cfg_to_first_level_max=%0d TU_cycles_min=%0d TU_cycles_max=%0d",
                        1<<k,first_cycles[k],min_cycles[k],max_cycles[k]);
        $display("PASS TQ chain cases=%0d samples=%0d cycles=%0d seed=%0d cycles_4=%0d cycles_8=%0d cycles_16=%0d cycles_32=%0d",
                 cases,samples,total_cycles,seed,cycles_by_size[2],cycles_by_size[3],cycles_by_size[4],cycles_by_size[5]);
        $finish;
    end
    // A full 720p search can exceed 100 million cycles even without stalls.
    initial begin #(64'd10000000000); $fatal(1,"TQ chain timeout"); end
endmodule
