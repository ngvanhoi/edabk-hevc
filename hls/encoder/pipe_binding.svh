// The two trial_lane instances supply synchronous memories and scoreboards.
// Only the single shared tu_pipe below contains arithmetic hardware.
wire front_slot, quant_slot, out_slot;
wire [6:0] a0,a1,b0,b1;
wire [9:0] addr,scan_addr;
wire [5:0] group_addr;
wire [8:0] price_addr;
wire scan_en,group_en,price_en,level_valid,level_last,rec_valid,rec_last;
wire [15:0] level;
wire [31:0] abs_sum;
wire [7:0] reconstructed;
wire level_ready=out_slot ? b.level_ready : a.level_ready;
wire rec_ready=out_slot ? b.rec_ready : a.rec_ready;
tu_descriptor slot0,slot1;
assign lane_start=0;
assign lane_error={2{error}};
`define BIND_TRIAL(L,S,D) \
    assign D={L.first_ctx,L.m[7:0],L.eff[5:0],L.s[2:0],L.ctx[2:0],L.comp[1:0], \
              L.order_id[1:0],L.hide[0],L.ts[0],L.rot[0],L.use_dst[0],2'b11}; \
    assign L.a0=a0; assign L.a1=a1; assign L.b0=b0; assign L.b1=b1; assign L.addr=addr; \
    assign L.scan_en=scan_en; assign L.group_en=group_en; assign L.price_en=price_en; \
    assign L.scan_addr=scan_addr; assign L.group_addr=group_addr; assign L.price_addr=price_addr; \
    assign L.level_valid=level_valid && out_slot==S; assign L.level_last=level_last; \
    assign L.level=level; assign L.abs_sum=abs_sum; assign L.reconstructed=reconstructed; \
    assign L.rec_valid=rec_valid && out_slot==S; assign L.rec_last=rec_last;
`BIND_TRIAL(a,0,slot0)
`BIND_TRIAL(b,1,slot1)
`undef BIND_TRIAL
tu_pipe pipe_dut(.*,
    .top0(front_slot ? b.top0 : a.top0),.top1(front_slot ? b.top1 : a.top1),
    .left0(front_slot ? b.left0 : a.left0),.left1(front_slot ? b.left1 : a.left1),
    .original(front_slot ? b.original : a.original),
    .price_data(quant_slot ? b.price_data : a.price_data),
    .scan_data(quant_slot ? b.scan_data : a.scan_data),
    .group_data(quant_slot ? b.group_data : a.group_data));
integer fq_cycles=0,qi_cycles=0;
always @(posedge clk) if(rst_n) begin
    if(front_slot && !quant_slot && pipe_dut.quant.state==pipe_dut.quant.RUN &&
       (pipe_dut.forward_path.state==pipe_dut.forward_path.ISSUE || pipe_dut.v)) fq_cycles++;
    if(quant_slot && !out_slot && (pipe_dut.fv && pipe_dut.fr ||
       pipe_dut.quant.state==pipe_dut.quant.RUN) &&
       (pipe_dut.inverse_path.state==pipe_dut.inverse_path.ISSUE || rec_valid)) qi_cycles++;
end
