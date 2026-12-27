// Buffered adapter for the DirectParallelRdoq HLS operator. One synchronous
// read port each for the programmed rate table, scan and group order.
module parallel_axis(
    input logic clk,rst_n,cfg_valid,
    output logic cfg_ready,
    input logic [2:0] cfg_log2_size,cfg_cbf_context,
    input logic [1:0] cfg_component,cfg_scan,
    input logic [5:0] cfg_effective_qp,
    input logic cfg_sign_hiding,cfg_skip,
    input logic [31:0] first_ctx,scan_data,group_data,price_data,
    output logic scan_en,group_en,price_en,
    output logic [9:0] scan_addr,
    output logic [5:0] group_addr,
    output logic [8:0] price_addr,
    input logic [31:0] s_axis_tdata,
    input logic s_axis_tvalid,s_axis_tlast,m_axis_tready,
    output logic s_axis_tready,m_axis_tvalid,m_axis_tlast,
    output logic [15:0] m_axis_tdata,
    output logic [31:0] abs_sum,
    output logic protocol_error
);
    typedef enum logic [2:0] {IDLE,LOAD,LAUNCH,RUN,READBACK,WAIT_BANKS} phase;
    phase state;
    logic [31:0] src[0:1023],quantized[0:1023];
    logic [9:0] index,last,src_addr,dst_addr;
    logic [31:0] src_q,dst_q,dst_d,cost;
    logic done,we,ce,src_en;
    // QP may change between requests. Refresh the two frequently accessed
    // price ranges every TU while the forward transform is still producing.
    logic [31:0] gt[0:47], mag[0:11], gt_q, mag_q;
    logic [5:0] gt_addr, fetch, returned;
    logic [3:0] mag_addr;
    logic [8:0] core_price_addr;
    logic gt_en, mag_en, core_price_en, returning;
    wire fetching = (state==LOAD || state==WAIT_BANKS) && fetch<60;
    assign price_en = fetching || core_price_en;
    assign price_addr = fetching ? 9'd276 + {3'b0,fetch} : core_price_addr;
    always_ff @(posedge clk) begin
        if(!rst_n) begin
            fetch<=0;
            returning<=0;
        end else begin
            if(cfg_valid && cfg_ready) fetch<=0;
            else if(fetching) fetch<=fetch+1'b1;
            returning<=fetching;
            returned<=fetch;
            if(returning) begin
                if(returned<48) gt[returned]<=price_data;
                else mag[returned[3:0]]<=price_data;
            end
        end
        if(gt_en) gt_q<=gt[gt_addr];
        if(mag_en) mag_q<=mag[mag_addr];
    end
    assign cfg_ready=state==IDLE && !protocol_error;
    assign s_axis_tready=state==LOAD;
    assign m_axis_tvalid=state==READBACK;
    assign m_axis_tlast=index==last;
    assign m_axis_tdata=quantized[index][15:0];
    always_ff @(posedge clk) begin
        if(src_en) src_q<=src[src_addr];
        if(ce) dst_q<=quantized[dst_addr];
        if(ce && we) quantized[dst_addr]<=dst_d;
        if(!rst_n) begin
            state<=IDLE; index<=0; protocol_error<=0;
        end else case(state)
            IDLE: if(cfg_valid && cfg_ready) begin
                last<=(11'd1<<(2*cfg_log2_size))-1'b1;
                index<=0; state<=LOAD;
            end
            LOAD: if(s_axis_tvalid) begin
                if(s_axis_tlast!=(index==last)) protocol_error<=1;
                src[index]<=s_axis_tdata;
                if(index==last) begin index<=0; state<=fetching ? WAIT_BANKS : LAUNCH; end
                else index<=index+1'b1;
            end
            WAIT_BANKS: if(!fetching) state<=LAUNCH;
            LAUNCH: state<=RUN;
            RUN: if(done) begin
                abs_sum<=cost; state<=READBACK;
                if(cost[31]) protocol_error<=1;
            end
            READBACK: if(m_axis_tready) begin
                if(index==last) state<=IDLE;
                else index<=index+1'b1;
            end
            default: protocol_error<=1;
        endcase
    end
    parallel_quant core(
        .ap_clk(clk),.ap_rst(!rst_n),.ap_start(state==LAUNCH),.ap_done(done),.ap_return(cost),
        .logSize({29'd0,cfg_log2_size}),.component_r({30'd0,cfg_component}),
        .effective({26'd0,cfg_effective_qp}),.scanType({30'd0,cfg_scan}),.firstCtx(first_ctx),
        .cbf({29'd0,cfg_cbf_context}),.hide(cfg_sign_hiding),.skip(cfg_skip),
        .gt_address0(gt_addr),.gt_ce0(gt_en),.gt_q0(gt_q),
        .mag_address0(mag_addr),.mag_ce0(mag_en),.mag_q0(mag_q),
        .scan_ce0(scan_en),.groups_ce0(group_en),.prices_ce0(core_price_en),.coeff_ce0(src_en),
        .scan_address0(scan_addr),.scan_q0(scan_data),.groups_address0(group_addr),
        .groups_q0(group_data),.prices_address0(core_price_addr),.prices_q0(price_data),
        .coeff_address0(src_addr),.coeff_q0(src_q),.levels_address0(dst_addr),
        .levels_q0(dst_q),.levels_d0(dst_d),.levels_we0(we),.levels_ce0(ce));
endmodule
