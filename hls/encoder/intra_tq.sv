// One TU in flight. The caller holds configuration through done.
// Supply reference and original samples from synchronous one-cycle memories.
module intra_tq (
    input logic clk,rst_n,start,
`ifdef DIRECT_PARALLEL
    input logic [31:0] first_ctx,scan_data,group_data,price_data,
    output logic scan_en,group_en,price_en,
    output logic [9:0] scan_addr,
    output logic [5:0] group_addr,
    output logic [8:0] price_addr,
`endif
    input logic [2:0] log_size,
    input logic [7:0] mode,
    input logic [5:0] qp,effective_qp,
    input logic [1:0] component_id,scan,
    input logic [2:0] cbf,
    input logic sdh,skip,rotate,dst,smoothing,strong_filter,
    output logic ready,done,error,
    output logic [6:0] a0,a1,b0,b1,
    input logic [7:0] top0,top1,left0,left1,
    output logic [9:0] addr,
    input logic [7:0] original,
    output logic signed [15:0] level,
    output logic level_valid,level_last,
    input logic level_ready,
    output logic [7:0] reconstructed,
    output logic rec_valid,rec_last,
    input logic rec_ready,
    output logic [31:0] abs_sum
);
    logic busy, sent_level, sent_rec, sent_intra, tq_ready, tq_error, pred_done, invalid;
    logic [7:0] pred[0:1023];
    logic [9:0] wr,rd;
    logic we;
    logic [7:0] prediction;
    logic [15:0] residual;
    logic signed [15:0] inverse;
    logic v,r,last;
    assign ready=!busy && tq_ready && !error;
    wire launch=start && ready && mode<=34 && log_size>=2 && log_size<=5;
    assign error=invalid || tq_error;
    always_ff @(posedge clk) begin
        if(!rst_n) begin
            busy<=0; invalid<=0; done<=0; rd<=0;
            sent_level<=0; sent_rec<=0; sent_intra<=0;
        end else begin
            done<=0;
            if(start && ready && !launch) invalid<=1;
            if(launch) begin
                busy<=1; rd<=0; sent_level<=0; sent_rec<=0; sent_intra<=0;
            end
            if(we) pred[wr]<=prediction;
            if(pred_done) sent_intra<=1;
            if(level_valid && level_ready && level_last) sent_level<=1;
            if(rec_valid && rec_ready) begin
                rd<=rd+1'b1;
                if(rec_last) sent_rec<=1;
            end
            if(busy && sent_level && sent_rec && sent_intra) begin
                busy<=0; done<=1;
            end
        end
    end
    wire signed [16:0] sample_sum=$signed({1'b0,pred[rd]})+$signed(inverse);
    assign reconstructed=sample_sum<0 ? 8'd0 : sample_sum>255 ? 8'd255 : sample_sum[7:0];
    hevc_intra predictor(
        .ap_clk(clk),.ap_rst_n(rst_n),.ap_start(launch),.ap_done(pred_done),
        .log2_size({5'd0,log_size}),.mode,.luma(component_id==0),.smoothing,.strong_r(strong_filter),
        .above_address0(a0),.above_address1(a1),.left_r_address0(b0),.left_r_address1(b1),
        .above_q0(top0),.above_q1(top1),.left_r_q0(left0),.left_r_q1(left1),
        .original_address0(addr),.original_q0(original),.prediction_address0(wr),
        .prediction_we0(we),.prediction_d0(prediction),
        .residual_TDATA(residual),.residual_TVALID(v),.residual_TREADY(r),.residual_TLAST(last));

`ifdef DIRECT_PARALLEL
`ifdef WIDE_TRANSFORM
    localparam bit USE_WIDE = 1;
`else
    localparam bit USE_WIDE = 0;
`endif
    tq_parallel #(.WIDE(USE_WIDE)) tq(.scan_en,.group_en,.price_en,.first_ctx,.scan_data,.group_data,.price_data,.scan_addr,.group_addr,.price_addr,
`else
    hevc_tq_top tq(
`endif
        .clk,.rst_n,.cfg_ready(tq_ready),.cfg_valid(launch),.cfg_log2_size(log_size),
        .cfg_dst(dst),.cfg_skip(skip),.cfg_rotate(rotate),.cfg_component(component_id),
        .cfg_scan(scan),.cfg_qp(qp),.cfg_effective_qp(effective_qp),.cfg_cbf_context(cbf),
        .cfg_sign_hiding(sdh),.s_axis_tdata(residual),.s_axis_tvalid(v),.s_axis_tready(r),
        .s_axis_tlast(last),.m_level_tdata(level),.m_level_tvalid(level_valid),
        .m_level_tready(level_ready),.m_level_tlast(level_last),.m_residual_tdata(inverse),
        .m_residual_tvalid(rec_valid),.m_residual_tready(rec_ready),.m_residual_tlast(rec_last),
        .abs_sum,.protocol_error(tq_error));
endmodule
