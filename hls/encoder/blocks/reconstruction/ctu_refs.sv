// One independent 4:2:0 tile, CTU size 64. See INTERFACE.md for the transaction.
// Only the winning, unfiltered reconstruction may advance the raster position.
module ctu_refs (
    input  logic clk, rst_n,
    input  logic frame_valid,
    output logic frame_ready,
    input  logic [12:0] frame_width, frame_height,
    output logic [11:0] ctu_x, ctu_y,
    output logic [6:0] ctu_w, ctu_h,
    output logic ctu_done, frame_done, error,

    output logic ref_valid,
    input  logic ref_ready,
    output logic [1:0] ref_comp,
    output logic [7:0] ref_index,
    output logic [15:0] ref_data,
    output logic [1:0] ref_available,
    output logic ref_last,

    input  logic rec_valid,
    output logic rec_ready,
    input  logic [31:0] rec_data,
    input  logic [3:0] rec_keep,
    input  logic rec_last,
    input  logic decision_valid, accept_ctu,
    output logic decision_ready
);
    typedef enum logic [2:0] {IDLE, SETUP, SEND, LOAD, DECIDE, STORE, ADVANCE, FAULT} state_t;
    state_t state;
    logic [12:0] width, height;
    logic [1:0] plane;
    logic [7:0] pos;
    logic [6:0] row, col;
    wire [12:0] rem_x = width - {1'b0,ctu_x};
    wire [12:0] rem_y = height - {1'b0,ctu_y};
    wire [6:0] pw = plane==0 ? ctu_w : ctu_w>>1;
    wire [6:0] ph = plane==0 ? ctu_h : ctu_h>>1;
    wire [7:0] n = plane==0 ? 8'd64 : 8'd32;
    wire [6:0] base = plane==0 ? 7'd0 : {2'b10,5'b0} + (plane==2 ? 7'd32 : 7'd0);
    wire [12:0] start_x = plane==0 ? {1'b0,ctu_x} : {1'b1,plane[1],ctu_x[11:1]};
    wire [12:0] top_count = plane==0 ? rem_x : rem_x>>1;
    wire [7:0] end_pos = n<<1;
    wire [6:0] segment = base + pos[6:0];
    wire corner_ok = ctu_x!=0 && ctu_y!=0;
    wire top_ok = pos==0 ? corner_ok : ctu_y!=0 && {5'b0,pos}<=top_count;
    wire side_ok = pos==0 ? corner_ok : ctu_x!=0 && pos<={1'b0,ph};

    // Published samples. Address ranges Y [0,4096), Cb [4096,6144), Cr [6144,8192).
    // The first CTU row never reads old top samples. The first column masks
    // old left/corner samples, including after a reset or a frame-size change.
    (* ram_style="block" *) logic [7:0] above [0:8191];
    logic [7:0] side [0:127];
    logic [7:0] corner [0:2], saved [0:2];
    logic [7:0] above_q, left_q, corner_q;
    wire next_ref = state==SEND && (!ref_valid || ref_ready) && !(ref_valid && ref_last);
    wire [12:0] read_addr = start_x + {5'b0,pos} - 13'd1;
    wire [12:0] write_addr = start_x + {5'b0,pos};
    wire [6:0] side_addr = segment - 7'd1;
    wire [7:0] top_sample = ref_index==0 ? corner_q : above_q;
    wire [7:0] left_sample = ref_index==0 ? corner_q : left_q;
    assign ref_data = {ref_available[1] ? left_sample : 8'd0,
                       ref_available[0] ? top_sample : 8'd0};
    assign frame_ready = rst_n && state==IDLE;
    assign rec_ready = rst_n && state==LOAD;
    assign decision_ready = rst_n && state==DECIDE;
    assign error = state==FAULT;

    // Tentative edges. A rejected CTU never writes the published memories.
    // Each row restarts on a word boundary, including odd-width chroma.
    logic [31:0] bottom [0:31];
    logic [7:0] right_edge [0:127];
    wire [6:0] remaining = pw-col;
    wire row_end = remaining<=4;
    wire plane_end = row_end && row==ph-1'b1;
    wire [3:0] keep = remaining>=4 ? 4'hf :
                      remaining==3 ? 4'h7 : remaining==2 ? 4'h3 : 4'h1;
    wire [1:0] last_byte = pw[1:0]-2'd1;
    wire [31:0] bottom_word = bottom[segment[6:2]];
    always_ff @(posedge clk) begin
        if (rec_ready && rec_valid) begin
            if (row==ph-1'b1) bottom[base[6:2]+col[6:2]] <= rec_data;
            if (row_end) right_edge[base+row] <= rec_data[8*last_byte+:8];
        end
        if (next_ref) begin
            above_q <= above[read_addr];
            left_q <= side[side_addr];
            corner_q <= corner[plane];
        end
        if (state==STORE) begin
            if (pos<pw) above[write_addr] <= bottom_word[8*pos[1:0]+:8];
            if (pos<ph) side[segment] <= right_edge[segment];
            if (pos==0) corner[plane] <= saved[plane];
        end
        // Preserve the last old sample above this CTU for the next CTU's
        // top-left. Use the accepted output, not the speculative RAM address.
        if (ref_valid && ref_ready && ref_index==(ref_comp==0 ? 64 : 32))
            saved[ref_comp] <= ref_data[7:0];
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= IDLE;
            ref_valid <= 0;
            ref_last <= 0;
            ctu_done <= 0;
            frame_done <= 0;
        end else begin
            ctu_done <= 0;
            frame_done <= 0;
            case (state)
                IDLE: if (frame_valid) begin
                    if (frame_width==0 || frame_height==0 || frame_width>4096 ||
                        frame_height>4096 || frame_width[0] || frame_height[0])
                        state <= FAULT;
                    else begin
                        width <= frame_width;
                        height <= frame_height;
                        ctu_x <= 0;
                        ctu_y <= 0;
                        state <= SETUP;
                    end
                end
                SETUP: begin
                    ctu_w <= rem_x>=64 ? 7'd64 : rem_x[6:0];
                    ctu_h <= rem_y>=64 ? 7'd64 : rem_y[6:0];
                    pos <= 0;
                    plane <= 0;
                    state <= SEND;
                end
                SEND: if (ref_valid && ref_ready && ref_last) begin
                    ref_valid <= 0;
                    ref_last <= 0;
                    row <= 0;
                    col <= 0;
                    plane <= 0;
                    state <= LOAD;
                end else if (next_ref) begin
                    ref_valid <= 1;
                    ref_comp <= plane;
                    ref_index <= pos;
                    ref_available <= {side_ok,top_ok};
                    ref_last <= plane==2 && pos==end_pos;
                    if (pos==end_pos) begin
                        if (plane!=2) plane <= plane+1'b1;
                        pos <= 0;
                    end else pos <= pos+1'b1;
                end
                LOAD: if (rec_valid) begin
                    if (rec_keep!=keep || rec_last!=(plane_end && plane==2)) state <= FAULT;
                    else if (plane_end) begin
                        row <= 0;
                        col <= 0;
                        if (plane==2) begin
                            plane <= 0;
                            state <= DECIDE;
                        end else plane <= plane+1'b1;
                    end else if (row_end) begin
                        row <= row+1'b1;
                        col <= 0;
                    end else col <= col+7'd4;
                end
                DECIDE: if (decision_valid) begin
                    pos <= 0;
                    state <= accept_ctu ? STORE : SETUP;
                end
                STORE: if (pos==n-1'b1) begin
                    pos <= 0;
                    if (plane==2) begin
                        ctu_done <= 1;
                        state <= ADVANCE;
                    end else plane <= plane+1'b1;
                end else pos <= pos+1'b1;
                ADVANCE: if (rem_x>64) begin
                    ctu_x <= ctu_x+12'd64;
                    state <= SETUP;
                end else if (rem_y>64) begin
                    ctu_x <= 0;
                    ctu_y <= ctu_y+12'd64;
                    state <= SETUP;
                end else begin
                    frame_done <= 1;
                    state <= IDLE;
                end
                default: state <= FAULT;
            endcase
        end
    end
endmodule
