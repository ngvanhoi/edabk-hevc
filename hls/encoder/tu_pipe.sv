// Two independent descriptors, one predictor, one forward transform, one
// quantizer and one inverse path. The caller owns both slots until retirement.
typedef struct packed {
    logic [31:0] first_ctx;
    logic [7:0] mode;
    logic [5:0] effective_qp;
    logic [2:0] log_size, cbf;
    logic [1:0] component_id, scan;
    logic sdh, skip, rotate, dst, smoothing, strong_filter;
} tu_descriptor;

module tu_pipe (
    input logic clk, rst_n, request_valid, paired, result_ready,
    output logic request_ready, result_valid, error,
    input tu_descriptor slot0, slot1,
    output logic front_slot, quant_slot, out_slot,
    output logic [6:0] a0,a1,b0,b1,
    input logic [7:0] top0,top1,left0,left1,original,
    output logic [9:0] addr,
    input logic [31:0] scan_data,group_data,price_data,
    output logic scan_en,group_en,price_en,
    output logic [9:0] scan_addr,
    output logic [5:0] group_addr,
    output logic [8:0] price_addr,
    output logic [31:0] abs_sum,
    output logic [15:0] level,
    output logic [7:0] reconstructed,
    output logic level_valid,level_last,rec_valid,rec_last,
    input logic level_ready,rec_ready
);
    tu_descriptor f,q,o;
    assign f=front_slot ? slot1 : slot0;
    assign q=quant_slot ? slot1 : slot0;
    assign o=out_slot ? slot1 : slot0;
    function automatic logic invalid(input tu_descriptor d);
        return d.log_size<2 || d.log_size>5 || d.mode>34 || d.effective_qp>51 ||
               d.cbf>4 || d.component_id>2 || d.scan>2 || (d.rotate && !d.skip) ||
               (d.dst && (d.log_size!=2 || d.skip || d.component_id!=0));
    endfunction
    logic busy, two, bad, f_error, q_error, i_error;
    logic next_front,next_quant,next_inverse;
    logic f_ready,q_ready,i_ready,p_done,p_complete;
    logic fv,fr,fl,qv,qr,ql,dv,dr,dl,dq_ready,dq_pending;
    logic [15:0] fd,qd,dd;
    logic signed [15:0] inverse;
    logic [31:0] sum;
    logic [7:0] prediction, pred[0:2047];
    logic [9:0] wr,rd;
    logic [15:0] residual;
    logic we,v,r,last;
    assign error=bad || f_error || q_error || i_error;
    assign request_ready=rst_n && !busy && !result_valid && !error && f_ready && q_ready && i_ready;
    wire accept=request_ready && request_valid;
    wire launch=accept && !invalid(slot0) && (!paired || !invalid(slot1));
    // ap_idle depends combinationally on ap_start. Remember ap_done instead.
    wire start_f=launch || (next_front && f_ready && p_complete);
    wire start_q=launch || (next_quant && q_ready);
    wire start_i=launch || (next_inverse && i_ready);

    // Advance tags separately. The second forward transform can run during
    // RDOQ 0 and hold its first coefficient until the quantizer accepts it.
    // Likewise, RDOQ 1 can load while inverse 0 is still draining.
    always_ff @(posedge clk) begin
        if(!rst_n) begin
            busy<=0; result_valid<=0; bad<=0; two<=0; p_complete<=0;
            front_slot<=0; quant_slot<=0; out_slot<=0;
            next_front<=0; next_quant<=0; next_inverse<=0; rd<=0;
        end else begin
            if(accept && !launch) bad<=1;
            if(launch) begin busy<=1; two<=paired; end
            if(start_f) begin next_front<=0; p_complete<=0; end
            else if(p_done) p_complete<=1;
            if(start_q) next_quant<=0;
            if(start_i) next_inverse<=0;
            if(fv && fr && fl && two && !front_slot) begin
                front_slot<=1; next_front<=1;
            end
            if(qv && qr && ql && two && !quant_slot) begin
                quant_slot<=1; next_quant<=1;
            end
            if(rec_valid && rec_ready) begin
                rd<=rec_last ? 0 : rd+1'b1;
                if(rec_last) begin
                    if(two && !out_slot) begin
                        out_slot<=1; next_inverse<=1;
                    end else begin
                        busy<=0; result_valid<=1;
                    end
                end
            end
            if(result_valid && result_ready) begin
                result_valid<=0; front_slot<=0; quant_slot<=0; out_slot<=0;
            end
        end
        if(we) pred[{front_slot,wr}]<=prediction;
    end
    hevc_intra predictor(
        .ap_clk(clk),.ap_rst_n(rst_n),.ap_start(start_f),.ap_done(p_done),
        .log2_size({5'd0,f.log_size}),.mode(f.mode),.luma(f.component_id==0),
        .smoothing(f.smoothing),.strong_r(f.strong_filter),
        .above_address0(a0),.above_address1(a1),.left_r_address0(b0),.left_r_address1(b1),
        .above_q0(top0),.above_q1(top1),.left_r_q0(left0),.left_r_q1(left1),
        .original_address0(addr),.original_q0(original),.prediction_address0(wr),
        .prediction_we0(we),.prediction_d0(prediction),
        .residual_TDATA(residual),.residual_TVALID(v),.residual_TREADY(r),.residual_TLAST(last));
    hevc_transform forward_path(
        .clk,.rst_n,.cfg_valid(start_f),.cfg_ready(f_ready),.cfg_inverse(1'b0),
        .cfg_log2_size(f.log_size),.cfg_dst(f.dst),.cfg_skip(f.skip),.cfg_rotate(f.rotate),
        .s_axis_tdata(residual),.s_axis_tvalid(v),.s_axis_tready(r),.s_axis_tlast(last),
        .m_axis_tdata(fd),.m_axis_tvalid(fv),.m_axis_tready(fr),.m_axis_tlast(fl),
        .protocol_error(f_error));
    parallel_axis quant(
        .clk,.rst_n,.cfg_valid(start_q),.cfg_ready(q_ready),.cfg_log2_size(q.log_size),
        .cfg_component(q.component_id),.cfg_scan(q.scan),.cfg_effective_qp(q.effective_qp),
        .cfg_cbf_context(q.cbf),.cfg_sign_hiding(q.sdh),.cfg_skip(q.skip),
        .scan_en,.group_en,.price_en,.first_ctx(q.first_ctx),.scan_data,.group_data,
        .price_data,.scan_addr,.group_addr,.price_addr,
        .s_axis_tdata({{16{fd[15]}},fd}),.s_axis_tvalid(fv),.s_axis_tready(fr),.s_axis_tlast(fl),
        .m_axis_tdata(qd),.m_axis_tvalid(qv),.m_axis_tready(qr),.m_axis_tlast(ql),
        .abs_sum(sum),.protocol_error(q_error));

    // Deliver each level to both consumers exactly once. A long stall on
    // level_last must also delay slot retirement after reconstruction.
    assign qr=quant_slot==out_slot && (!level_valid || level_ready) && (!dq_pending || dq_ready);
    always_ff @(posedge clk) begin
        if(!rst_n) begin
            level_valid<=0; dq_pending<=0;
        end else if(qv && qr) begin
            level<=qd; level_last<=ql; level_valid<=1; dq_pending<=1; abs_sum<=sum;
        end else begin
            if(level_ready) level_valid<=0;
            if(dq_ready) dq_pending<=0;
        end
    end
    hevc_dequant dequant(
        .clk,.rst_n,.s_log2_size(o.log_size),.s_effective_qp(o.effective_qp),
        .s_axis_tdata(level),.s_axis_tvalid(dq_pending),.s_axis_tready(dq_ready),
        .s_axis_tlast(level_last),.m_axis_tdata(dd),.m_axis_tvalid(dv),
        .m_axis_tready(dr),.m_axis_tlast(dl));
    logic iv,il;
    // Hold the *first* output of the inverse until the level buffer drains.
    // The independent level output can be stalled for an arbitrary time.
    hevc_transform inverse_path(
        .clk,.rst_n,.cfg_valid(start_i),.cfg_ready(i_ready),.cfg_inverse(1'b1),
        .cfg_log2_size(o.log_size),.cfg_dst(o.dst),.cfg_skip(o.skip),.cfg_rotate(o.rotate),
        .s_axis_tdata(dd),.s_axis_tvalid(dv),.s_axis_tready(dr),.s_axis_tlast(dl),
        .m_axis_tdata(inverse),.m_axis_tvalid(iv),.m_axis_tready(rec_ready && !level_valid),
        .m_axis_tlast(il),.protocol_error(i_error));
    assign rec_valid=iv && !level_valid;
    assign rec_last=il;
    wire signed [16:0] pixel=$signed({1'b0,pred[{out_slot,rd}]})+$signed(inverse);
    assign reconstructed=pixel<0 ? 8'd0 : pixel>255 ? 8'd255 : pixel[7:0];
endmodule
