// One CTU = 85 beats, in partition.cpp slot order. Header only on beat 0.
// [63:0] bits, [127:64] distortion, [159:128] split cost, [160] skip,
// [161] NxN, [168:162] width, [175:169] height, [181:176] QP.
// Each output beat is {distortion,rate,TU}. TLAST marks the final TU.
// Malformed packets produce one packet_error pulse and no output.
module partition_axis (
    input  logic         clk, rst_n,
    input  logic [191:0] s_axis_tdata,
    input  logic         s_axis_tvalid, s_axis_tlast,
    output logic         s_axis_tready,
    output logic [159:0] m_axis_tdata,
    output logic         m_axis_tvalid, m_axis_tlast,
    input  logic         m_axis_tready,
    output logic         packet_error
);
    typedef enum logic [1:0] {LOAD, DISCARD, START, RUN} state_t;
    state_t state;
    logic [6:0] slot, width, height;
    logic [5:0] qp;
    wire [6:0] w_in = s_axis_tdata[168:162];
    wire [6:0] h_in = s_axis_tdata[175:169];
    wire bad_header = w_in==0 || h_in==0 || w_in>64 || h_in>64 ||
                      |w_in[2:0] || |h_in[2:0] || s_axis_tdata[181:176]>51;
    logic [63:0] bits_mem [0:84], dist_mem [0:84];
    logic [31:0] flags [0:84], results [0:255];
    logic skips [0:84], parts [0:84];
    logic [63:0] bits_q, dist_q, saved_rate, saved_dist;
    logic [31:0] flags_q, tu;
    logic skip_q, part_q;
    wire [6:0] ab, ad, af, as_, an;
    wire eb, ed, ef, es, en, done, rv, dv, we, ce;
    wire [7:0] wa;
    wire [31:0] wd, count;
    wire [63:0] rate, distortion;
    logic [8:0] remaining;
    logic [7:0] rd;
    wire start_core = state==START && remaining==0 && !m_axis_tvalid;
    assign s_axis_tready = rst_n && (state==LOAD || state==DISCARD);
    assign m_axis_tdata = {saved_dist,saved_rate,tu};

    partition core (
        .ap_clk(clk), .ap_rst(!rst_n), .ap_start(start_core), .ap_done(done),
        .ap_ready(), .ap_idle(), .w({25'b0,width}), .h({25'b0,height}), .qp({26'b0,qp}),
        .leafBits_address0(ab), .leafBits_ce0(eb), .leafBits_q0(bits_q),
        .leafDist_address0(ad), .leafDist_ce0(ed), .leafDist_q0(dist_q),
        .splitFlag_address0(af), .splitFlag_ce0(ef), .splitFlag_q0(flags_q),
        .skip_address0(as_), .skip_ce0(es), .skip_q0({7'b0,skip_q}),
        .nxn_address0(an), .nxn_ce0(en), .nxn_q0({7'b0,part_q}),
        .tus_address0(wa), .tus_ce0(ce), .tus_we0(we), .tus_d0(wd),
        .rate(rate), .rate_ap_vld(rv), .distortion(distortion), .distortion_ap_vld(dv),
        .ap_return(count)
    );

    // Synchronous reads. Every slot is overwritten before a valid start.
    always_ff @(posedge clk) begin
        if (s_axis_tvalid && s_axis_tready && state==LOAD) begin
            bits_mem[slot] <= s_axis_tdata[63:0];
            dist_mem[slot] <= s_axis_tdata[127:64];
            flags[slot] <= s_axis_tdata[159:128];
            skips[slot] <= s_axis_tdata[160];
            parts[slot] <= s_axis_tdata[161];
        end
        if (eb) bits_q <= bits_mem[ab];
        if (ed) dist_q <= dist_mem[ad];
        if (ef) flags_q <= flags[af];
        if (es) skip_q <= skips[as_];
        if (en) part_q <= parts[an];
        if (state==RUN && ce && we) results[wa] <= wd;
        if (state==RUN && rv) saved_rate <= rate;
        if (state==RUN && dv) saved_dist <= distortion;
        if (remaining!=0 && (!m_axis_tvalid || m_axis_tready)) tu <= results[rd];
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= LOAD;
            slot <= 0;
            packet_error <= 0;
            remaining <= 0;
            rd <= 0;
            m_axis_tvalid <= 0;
            m_axis_tlast <= 0;
        end else begin
            packet_error <= 0;
            if (!m_axis_tvalid || m_axis_tready) begin
                m_axis_tvalid <= remaining!=0;
                m_axis_tlast <= remaining==1;
                if (remaining!=0) begin
                    rd <= rd + 1'b1;
                    remaining <= remaining - 1'b1;
                end
            end
            case (state)
                LOAD: if (s_axis_tvalid) begin
                    if (slot==0) begin
                        width <= w_in;
                        height <= h_in;
                        qp <= s_axis_tdata[181:176];
                    end
                    if ((slot==0 && bad_header) || s_axis_tlast!=(slot==84)) begin
                        slot <= 0;
                        packet_error <= 1;
                        if (!s_axis_tlast) state <= DISCARD;
                    end else if (s_axis_tlast) begin
                        slot <= 0;
                        state <= START;
                    end else slot <= slot + 1'b1;
                end
                DISCARD: if (s_axis_tvalid && s_axis_tlast) state <= LOAD;
                START: if (start_core) state <= RUN;
                RUN: if (done) begin
                    // The next CTU may load while the previous result drains.
                    state <= LOAD;
                    rd <= 0;
                    if (count==0 || count>256) packet_error <= 1;
                    else remaining <= count[8:0];
                end
            endcase
        end
    end
endmodule
