`timescale 1ns/1ps
module tb_quant;
    logic clk=0, rst_n=0;
    always #5 clk=!clk;
    `include "ready_pattern.svh"
    logic cfg_valid=0, cfg_ready;
    integer log2_n, comp, qp, offset, scan, cbf, sdh, skip, expected_sum, effective;
    logic signed [31:0] input_data;
    logic input_valid=0, input_last=0, input_ready;
    logic signed [15:0] output_data;
    logic output_valid, output_last, error;
    logic [31:0] abs_sum;
    logic [31:0] inputs [0:1023];
    logic [15:0] expected [0:1023];
    integer count=0, received=0, cases=0;
    integer cfg_cycle, first_cycle, min_period=1000000, max_period=0, max_latency=0;
    longint samples=0;
    logic stalled=0;
    logic [48:0] held;
    hevc_quant_rdoq dut (
        .clk,.rst_n,.cfg_valid,.cfg_ready,.cfg_log2_size(log2_n[2:0]),
        .cfg_component(comp[1:0]),.cfg_scan(scan[1:0]),.cfg_qp(qp[5:0]),
        .cfg_effective_qp(effective[5:0]),.cfg_cbf_context(cbf[2:0]),.cfg_sign_hiding(sdh[0]),
        .s_axis_tdata(input_data),.s_axis_tvalid(input_valid),.s_axis_tlast(input_last),.s_axis_tready(input_ready),
        .m_axis_tdata(output_data),.m_axis_tvalid(output_valid),.m_axis_tlast(output_last),
        .m_axis_tready(ready_pattern),.abs_sum,.protocol_error(error)
    );
    always @(posedge clk) if (rst_n) begin
        if (error) $fatal(1,"RDOQ protocol error");
        if (stalled && (!output_valid || {abs_sum,output_last,output_data} !== held))
            $fatal(1,"RDOQ output changed under backpressure");
        stalled=output_valid && !ready_pattern;
        held={abs_sum,output_last,output_data};
        if (output_valid && ready_pattern) begin
            if (received>=count || output_data !== expected[received] || output_last !== (received==count-1))
                $fatal(1,"RDOQ case=%0d qp=%0d eff=%0d log2=%0d comp=%0d scan=%0d sdh=%0d pos=%0d got=%h expected=%h",
                    cases,qp,effective,log2_n,comp,scan,sdh,received,output_data,expected[received]);
            if (abs_sum !== 32'(expected_sum))
                $fatal(1,"RDOQ abs_sum case=%0d got=%0d expected=%0d",cases,abs_sum,expected_sum);
            if (received==0) first_cycle=cycle;
            received++;
        end
    end
    initial begin
        integer fd, previous_qp, previous_size, prepare_cycles, last_input;
        integer read_log2_n, read_comp, read_qp, read_scan, read_cbf, read_sdh, read_effective;
        bit previous_chroma, all_zero;
        previous_qp=-1; previous_size=-1; previous_chroma=0;
        fd=$fopen("rdoq.vec","r");
        if (fd==0) $fatal(1,"Missing rdoq.vec");
        repeat (3) @(negedge clk);
        rst_n=1;
        while ($fscanf(fd, "%d %d %d %d %d %d %d %d %d %d",
                       read_log2_n, read_comp, read_qp, offset, read_scan, read_cbf,
                       read_sdh, skip, expected_sum, read_effective) == 10) begin
            // As in tb_tq, drive ports explicitly. Some simulators do not
            // reschedule combinational logic on a write made by $fscanf.
            log2_n = read_log2_n;
            comp = read_comp;
            qp = read_qp;
            scan = read_scan;
            cbf = read_cbf;
            sdh = read_sdh;
            effective = read_effective;
            count=1 << (2*log2_n); received=0; all_zero=1;
            for (integer i=0;i<count;i=i+1) begin
                if ($fscanf(fd,"%h %h",inputs[i],expected[i])!=2) $fatal(1,"Truncated RDOQ vector");
                if (inputs[i]!=0) all_zero=0;
            end
            // Refresh the 202 context rates (plus three drain cycles) only
            // on a new slice QP. Rebuild the last-position prefixes for a
            // new channel or size. Each group index needs one clock.
            prepare_cycles=qp!=previous_qp ? 205 : 0;
            if (qp!=previous_qp || log2_n!=previous_size || (comp!=0)!=previous_chroma)
                prepare_cycles+=2*log2_n;
            previous_qp=qp; previous_size=log2_n; previous_chroma=comp!=0;
            @(negedge clk); cfg_valid=1;
            do @(posedge clk); while (!cfg_ready);
            cfg_cycle=cycle;
            @(negedge clk); cfg_valid=0;
            for (integer i=0;i<count;i=i+1) begin
                // Bubble insertion also exercises a producer that can pause.
                if (seed!=0 && i%11==0) begin input_valid=0; @(negedge clk); end
                input_valid=1; input_data=inputs[i]; input_last=(i==count-1);
                do @(posedge clk); while (!input_ready);
                if (seed==0 && i==0 && cycle-cfg_cycle!=prepare_cycles+1)
                    $fatal(1,"RDOQ initialization latency case=%0d",cases);
                last_input=cycle;
                @(negedge clk);
            end
            input_valid=0;
            wait(received==count);
            if (seed==0 && all_zero && first_cycle-last_input!=4)
                $fatal(1,"RDOQ zero block fast path case=%0d",cases);
            if (cycle+1-cfg_cycle<min_period) min_period=cycle+1-cfg_cycle;
            if (cycle+1-cfg_cycle>max_period) max_period=cycle+1-cfg_cycle;
            @(negedge clk); cases++; samples+=longint'(count);
            if (first_cycle-cfg_cycle>max_latency) max_latency=first_cycle-cfg_cycle;
        end
        if (cases!=884) $fatal(1,"Incomplete RDOQ sweep");
        if (seed==0)
            $display("RDOQ cfg_to_first_max=%0d TU_cycles_min=%0d TU_cycles_max=%0d",
                     max_latency,min_period,max_period);
        $display("PASS RDOQ cases=%0d samples=%0d seed=%0d",cases,samples,seed);
        $finish;
    end
    initial begin #1000000000; $fatal(1,"RDOQ timeout"); end
endmodule
