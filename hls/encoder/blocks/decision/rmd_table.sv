// One CTU at a time. Write the PreAnalysis RAM port to completion before
// issuing PU requests. Keep the PU order of the reconstructed neighbours.
module rmd_table (
    input logic clk,rst_n,
    input logic table_we,
    input logic [12:0] table_addr,
    input logic [31:0] table_data,
    input logic request,
    output logic ready,
    input logic [8:0] slot,
    input logic [6:0] size,
    input logic [5:0] qp,
    input logic signed [6:0] left,above,
    input logic [95:0] late_satd,
    input logic [63:0] rate,
    output logic valid,
    input logic accept,
    output logic [17:0] modes,mpm,
    output logic [1:0] count,
    output logic error
);
    typedef enum logic [2:0] {IDLE,FETCH,LAUNCH,RUN,RESULT,FAULT} state_t;
    state_t state;
    logic [31:0] ram[0:4432],row_q;
    logic [12:0] ptr;
    logic [3:0] index;
    logic [31:0] angles[0:4],satd[0:9],rates[0:1];
    logic signed [6:0] l,a;
    logic [5:0] q;
    logic [6:0] n;
    logic [31:0] angles_q0,satd_q0,rate_q0,mpm_q0;
    wire [2:0] angles_address0;
    wire [3:0] satd_address0;
    wire rate_address0;
    wire [1:0] modes_address0,mpm_address0,mpm_address1;
    wire angles_ce0,satd_ce0,rate_ce0,modes_we0,modes_ce0;
    wire mpm_ce0,mpm_ce1,mpm_we0,mpm_we1,done;
    wire [31:0] modes_d0,mpm_d0,mpm_d1,rc;
    assign ready=rst_n && state==IDLE && !table_we;
    assign valid=rst_n && state==RESULT;
    assign error=state==FAULT;

    // Last 341 words are the skip/TS masks for the CU/TU controller.
    always_ff @(posedge clk) begin
        if (table_we && table_addr<4433) ram[table_addr]<=table_data;
        if (state==FETCH && index<13) row_q<=ram[ptr];
        if (angles_ce0) angles_q0<=angles[angles_address0];
        if (satd_ce0) satd_q0<=satd[satd_address0];
        if (rate_ce0) rate_q0<=rates[rate_address0];
        if (mpm_ce0) mpm_q0<={26'd0,mpm[mpm_address0*6+:6]};
        if (mpm_ce0 && mpm_we0) mpm[mpm_address0*6+:6]<=mpm_d0[5:0];
        if (mpm_ce1 && mpm_we1) mpm[mpm_address1*6+:6]<=mpm_d1[5:0];
        if (modes_ce0 && modes_we0) modes[modes_address0*6+:6]<=modes_d0[5:0];
    end
    shortlist ranker (
        .ap_clk(clk),.ap_rst(!rst_n),.ap_start(state==LAUNCH),.ap_done(done),
        .ap_ready(),.ap_idle(),.ap_return(rc),.left_r({{25{l[6]}},l}),.above({{25{a[6]}},a}),
        .qp({26'd0,q}),.size({25'd0,n}),
        .angles_address0,.angles_ce0,.angles_q0,.satd_address0,.satd_ce0,.satd_q0,
        .rate_address0,.rate_ce0,.rate_q0,.modes_address0,.modes_ce0,.modes_we0,.modes_d0,
        .mpm_address0,.mpm_ce0,.mpm_we0,.mpm_d0,.mpm_q0,.mpm_address1,.mpm_ce1,.mpm_we1,.mpm_d1
    );
    always_ff @(posedge clk) begin
        if (!rst_n) state<=IDLE;
        else if (table_we && state!=IDLE) state<=FAULT;
        else case (state)
            IDLE: if (request && ready) begin
                l<=left; a<=above; n<=size; q<=qp;
                ptr<=slot*13;
                index<=0;
                for (int i=0;i<3;i++) satd[7+i]<=late_satd[i*32+:32];
                rates[0]<=rate[31:0];
                rates[1]<=rate[63:32];
                state<=slot<341 ? FETCH : FAULT;
            end
            FETCH: begin
                ptr<=ptr+1'b1;
                index<=index+1'b1;
                if (index==1 && !row_q[0]) state<=FAULT;
                if (index>=2 && index<=6) angles[index-2]<=row_q;
                if (index>=7) satd[index-7]<=row_q;
                if (index==13) state<=LAUNCH;
            end
            LAUNCH: state<=RUN;
            RUN: if (done) begin
                count<=rc[1:0];
                state<=(rc==2 || rc==3) ? RESULT : FAULT;
            end
            RESULT: if (accept) state<=IDLE;
            default: state<=FAULT;
        endcase
    end
endmodule
