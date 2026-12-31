// Four raster CTUs from the first 128x128 model frame. Reject and replay
// CTU 2 once so its original top row must survive a poisoned reconstruction.
module ctu_refs_bist (
    input logic clk, rst_n,
    output logic done, failed,
    output logic [31:0] cycles, index
);
    typedef enum logic [2:0] {START, CHECK_REF, SEND_REC, DECIDE, FINISH} phase_t;
    phase_t phase;
    logic [15:0] expected [0:1035], expected_q;
    logic [31:0] pixels [0:6143], pixels_q;
    initial begin
        $readmemh("refs.mem",expected);
        $readmemh("pixels.mem",pixels);
    end
    logic [1:0] ctu;
    logic [2:0] commits;
    logic retried;
    logic [8:0] ref_pos;
    logic [10:0] pix_pos, ref_base;
    logic [12:0] pix_base;
    wire retry = ctu==2 && !retried;
    wire frame_ready, frame_done, ctu_done, error;
    wire [11:0] x,y;
    wire [6:0] w,h;
    wire ref_valid, ref_last, rec_ready, decision_ready;
    wire [1:0] ref_comp, ref_available;
    wire [7:0] ref_index;
    wire [15:0] ref_data;
    wire ref_ready = phase==CHECK_REF && !done && cycles[3:0]!=0;
    wire rec_valid = phase==SEND_REC && !done;
    wire take_ref = ref_valid && ref_ready;
    wire take_pixel = rec_valid && rec_ready;
    wire [10:0] addr = ref_base + {2'b0,ref_pos};
    wire [12:0] pix_addr = pix_base + {2'b0,pix_pos};
    wire [1:0] comp = ref_pos<129 ? 0 : ref_pos<194 ? 1 : 2;
    wire [7:0] k = comp==0 ? ref_pos[7:0] :
                   comp==1 ? ref_pos[7:0]-8'd129 : ref_pos[7:0]-8'd194;
    wire [7:0] n = comp==0 ? 64 : 32;
    wire above = ctu[1] && (k==0 ? ctu[0] : !ctu[0] || k<=n);
    wire side = ctu[0] && (k==0 ? ctu[1] : k<=n);
    wire mismatch = ref_data!=expected_q || ref_last!=(ref_pos==258) ||
                    ref_comp!=comp || ref_index!=k || ref_available!={side,above} ||
                    x!={5'd0,ctu[0],6'd0} || y!={5'd0,ctu[1],6'd0} || w!=64 || h!=64;

    ctu_refs dut(
        .clk, .rst_n, .frame_valid(phase==START), .frame_ready,
        .frame_width(13'd128), .frame_height(13'd128), .ctu_x(x), .ctu_y(y),
        .ctu_w(w), .ctu_h(h), .ctu_done, .frame_done, .error,
        .ref_valid, .ref_ready, .ref_comp, .ref_index, .ref_data, .ref_available, .ref_last,
        .rec_valid, .rec_ready, .rec_data(retry ? ~pixels_q : pixels_q),
        .rec_keep(4'hf), .rec_last(pix_pos==1535),
        .decision_valid(phase==DECIDE), .accept_ctu(!retry), .decision_ready
    );

    // Prefetch the next word only on transfer. Reload both ROM heads during
    // the setup cycles after a rejection or an accepted CTU.
    always_ff @(posedge clk) begin
        expected_q <= expected[addr + (take_ref && ref_pos!=258)];
        pixels_q <= pixels[pix_addr + (take_pixel && pix_pos!=1535)];
    end
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            phase <= START;
            done <= 0;
            failed <= 0;
            cycles <= 0;
            index <= 0;
            commits <= 0;
            retried <= 0;
            ctu <= 0;
            ref_base <= 0;
            pix_base <= 0;
            ref_pos <= 0;
            pix_pos <= 0;
        end else if (!done) begin
            cycles <= cycles+1;
            if (ctu_done) commits <= commits+1'b1;
            if (error || cycles>=20000 || (take_ref && mismatch) ||
                (frame_done && phase!=FINISH)) begin
                failed <= 1;
                done <= 1;
                index <= {21'd0,addr};
            end else case (phase)
                START: if (frame_ready) phase <= CHECK_REF;
                CHECK_REF: if (take_ref) begin
                    index <= {21'd0,addr};
                    if (ref_last) phase <= SEND_REC;
                    else ref_pos <= ref_pos+1'b1;
                end
                SEND_REC: if (take_pixel) begin
                    if (pix_pos==1535) phase <= DECIDE;
                    else pix_pos <= pix_pos+1'b1;
                end
                DECIDE: if (decision_ready) begin
                    ref_pos <= 0;
                    pix_pos <= 0;
                    phase <= CHECK_REF;
                    if (retry) retried <= 1;
                    else if (ctu==3) phase <= FINISH;
                    else begin
                        ref_base <= ref_base+11'd259;
                        pix_base <= pix_base+13'd1536;
                        ctu <= ctu+1'b1;
                    end
                end
                FINISH: if (frame_done) begin
                    done <= 1;
                    failed <= !retried || commits!=4 || index!=1035;
                end
                default: begin done <= 1; failed <= 1; end
            endcase
        end
    end
endmodule
