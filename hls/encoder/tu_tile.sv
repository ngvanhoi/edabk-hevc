// Each bank owns a TU from its header up to the last output handshake.
// The producer may authorize overlap only for independent adjacent trials.
// See INTERFACE.md for the packet fields and the reference dependency rule.
module tu_tile (
    input logic clk, rst_n, dual_enable,
    input logic [79:0] s_axis_tdata,
    input logic s_axis_tvalid, s_axis_tlast,
    output logic s_axis_tready,
    output logic [55:0] m_axis_tdata,
    output logic m_axis_tvalid, m_axis_tlast,
    input logic m_axis_tready,
    output logic error,
    output logic [1:0] running, occupied, finished,
    output logic loading, paired_start
);
    logic [79:0] data;
    logic valid, last, wr, head, overlap;
    logic [9:0] index, limit;
    logic [1:0] loaded, fault, have_prices;
    logic [38:0] cfg [0:1];
    wire [1:0] ready, done, bad, present, tail;
    wire [55:0] result [0:1];
    wire accept = loading || !occupied[wr];
    wire consume = valid && accept && !error;
    wire [9:0] size_mask = (11'd1 << {data[2:0],1'b0}) - 1'b1;
    wire [38:0] prev = cfg[!wr];
    wire same_kind = (prev[22:21]==0 && data[22:21]==0) ||
                     (prev[22:21]==1 && data[22:21]==2);
    wire compatible = same_kind && prev[2:0]==data[2:0] &&
                      prev[14:9]==data[14:9] && !prev[29] && !data[29] &&
                      prev[31]==data[31] && !prev[37];
    wire invalid = data[2:0]<2 || data[2:0]>5 || data[8:3]>34 ||
                   data[14:9]>51 || data[20:15]>51 || data[22:21]==3 ||
                   data[24:23]==3 || data[27:25]>4 ||
                   data[36:32]>(data[22:21]==0 ? 27 : 15) ||
                   (!data[38] && !have_prices[wr]);
    wire retire = m_axis_tvalid && m_axis_tready && m_axis_tlast;
    assign error = |bad || |fault;
    assign s_axis_tready = rst_n && !error && (!valid || accept);
    assign m_axis_tvalid = present[head] && !error;
    assign m_axis_tlast = tail[head];
    assign m_axis_tdata = result[head];
    wire [1:0] launch;
    assign paired_start = |(launch & {~head,head});

    // Register the incoming RAM data and its framing together. An occupied
    // slot may block the buffered header without dropping the next word.
    always_ff @(posedge clk) begin
        if (!rst_n) valid <= 0;
        else if (s_axis_tready) begin
            valid <= s_axis_tvalid;
            last <= s_axis_tlast;
            data <= s_axis_tdata;
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            head <= 0;
            wr <= 0;
            loading <= 0;
            overlap <= 0;
            index <= 0;
            limit <= 0;
            have_prices <= 0;
            fault <= 0;
        end else begin
            if (retire) head <= !head;
            if (consume && !loading) begin
                if (invalid || last) fault[0] <= 1;
                cfg[wr] <= data[38:0];
                overlap <= dual_enable && data[37] && occupied[!wr] && compatible;
                limit <= data[38] && size_mask<511 ? 10'd511 : size_mask;
                index <= 0;
                loading <= 1;
            end else if (consume) begin
                if (last != (index==limit)) fault[1] <= 1;
                index <= index+1'b1;
                if (last) begin
                    have_prices[wr] <= 1;
                    loading <= 0;
                    wr <= !wr;
                end
            end
        end
    end
    for (genvar g=0;g<2;g++) begin : bank
        wire fill = consume && wr==g;
        wire unload = retire && head==g;
        logic independent;
        assign launch[g] = rst_n && !error && loaded[g] && ready[g] &&
                            (head==g || independent);
        always_ff @(posedge clk) begin
            if (!rst_n) begin
                occupied[g] <= 0;
                loaded[g] <= 0;
                running[g] <= 0;
                finished[g] <= 0;
                independent <= 0;
            end else begin
                if (fill && !loading) occupied[g] <= 1;
                if (fill && loading && last) begin
                    loaded[g] <= 1;
                    independent <= overlap;
                end
                if (launch[g]) begin
                    running[g] <= 1;
                    loaded[g] <= 0;
                end
                if (done[g]) begin
                    running[g] <= 0;
                    finished[g] <= 1;
                end
                if (unload) begin
                    occupied[g] <= 0;
                    finished[g] <= 0;
                end
            end
        end
        tu_tile_lane lane(
            .clk, .rst_n, .cfg(cfg[g]), .load(fill && loading), .index, .data(data[71:0]),
            .start(launch[g]), .ready(ready[g]), .done(done[g]), .error(bad[g]),
            .finished(finished[g]), .send(head==g && m_axis_tready && !error),
            .payload(result[g]), .present(present[g]), .tail(tail[g])
        );
    end
endmodule

module tu_tile_lane (
    input logic clk, rst_n,
    input logic [38:0] cfg,
    input logic load,
    input logic [9:0] index,
    input logic [71:0] data,
    input logic start, finished, send,
    output logic ready, done, error,
    output logic [55:0] payload,
    output logic present, tail
);
    logic [7:0] src[0:1023], above[0:127], side[0:127];
    logic [9:0] scans[0:1023];
    logic [5:0] groups[0:63];
    logic [31:0] prices[0:511];
    logic [7:0] top0, top1, left0, left1, original;
    logic [9:0] scan_q;
    logic [5:0] group_q;
    logic [31:0] price_data;
    wire [9:0] addr, scan_addr;
    wire [6:0] a0,a1,b0,b1;
    wire [5:0] group_addr;
    wire [8:0] price_addr;
    wire scan_en, group_en, price_en;
    always_ff @(posedge clk) begin
        if (load) begin
            src[index] <= data[7:0];
            scans[index] <= data[33:24];
            if (index<128) begin
                above[index[6:0]] <= data[15:8];
                side[index[6:0]] <= data[23:16];
            end
            if (index<64) groups[index[5:0]] <= data[39:34];
            if (cfg[38] && index<512) prices[index[8:0]] <= data[71:40];
        end
        original <= src[addr];
        top0 <= above[a0];
        top1 <= above[a1];
        left0 <= side[b0];
        left1 <= side[b1];
        if (scan_en) scan_q <= scans[scan_addr];
        if (group_en) group_q <= groups[group_addr];
        if (price_en) price_data <= prices[price_addr];
    end
    wire [15:0] level;
    wire [7:0] reconstructed;
    wire [31:0] abs_sum;
    wire level_valid,level_last,rec_valid,rec_last,core_error;
    intra_tq engine(
        .clk,.rst_n,.start,.ready,.done,.error(core_error),
        .first_ctx({27'b0,cfg[36:32]}),.scan_data({22'b0,scan_q}),
        .group_data({26'b0,group_q}),.price_data,.scan_addr,.scan_en,
        .price_en,.price_addr,.group_en,.group_addr,
        .log_size(cfg[2:0]),.mode({2'b0,cfg[8:3]}),.qp(cfg[14:9]),
        .effective_qp(cfg[20:15]),.component_id(cfg[22:21]),.scan(cfg[24:23]),
        .cbf(cfg[27:25]),.sdh(cfg[28]),.skip(cfg[29]),.rotate(cfg[30]),.dst(cfg[31]),
        .smoothing(1'b1),.strong_filter(1'b1),.a0,.a1,.b0,.b1,.top0,.top1,.left0,.left1,
        .addr,.original,.level,.level_valid,.level_last,.level_ready(1'b1),
        .reconstructed,.rec_valid,.rec_last,.rec_ready(1'b1),.abs_sum
    );
    logic [15:0] levels[0:1023], level_q;
    logic [7:0] pixels[0:1023], pixel_q;
    logic [31:0] sum;
    logic [9:0] li, ri, rd, final_idx;
    logic malformed;
    assign error = core_error || malformed;
    assign payload = {sum,level_q,pixel_q};
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            malformed <= 0;
            li <= 0;
            ri <= 0;
            rd <= 0;
            present <= 0;
            tail <= 0;
        end else if (start) begin
            li <= 0;
            ri <= 0;
            rd <= 0;
            final_idx <= (11'd1 << {cfg[2:0],1'b0}) - 1'b1;
        end else begin
            if (level_valid) begin
                if (level_last != (li==final_idx)) malformed <= 1;
                li <= li+1'b1;
                sum <= abs_sum;
            end
            if (rec_valid) begin
                if (rec_last != (ri==final_idx)) malformed <= 1;
                ri <= ri+1'b1;
            end
            if (present && send && tail) begin
                present <= 0;
                tail <= 0;
            end else if (finished && (!present || send)) begin
                present <= 1;
                tail <= rd==final_idx;
                rd <= rd+1'b1;
            end
        end
    end
    always_ff @(posedge clk) begin
        if (level_valid) levels[li] <= level;
        if (rec_valid) pixels[ri] <= reconstructed;
        if (finished && (!present || send)) begin
            level_q <= levels[rd];
            pixel_q <= pixels[rd];
        end
    end
endmodule
