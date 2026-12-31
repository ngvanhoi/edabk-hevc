// CU reducer -> ordered pre-DBF raster -> inter-CTU reference RAM.
// Sources hold their candidate memories until the tree result is returned.
module cu_commit (
    input logic clk, rst_n, frame_valid,
    output logic frame_ready,
    input logic [12:0] frame_width, frame_height,
    output logic [11:0] ctu_x, ctu_y,
    output logic [6:0] ctu_w, ctu_h,
    output logic ctu_done, frame_done, error,
    output logic ref_valid, ref_last,
    input logic ref_ready,
    output logic [1:0] ref_comp, ref_available,
    output logic [7:0] ref_index,
    output logic [15:0] ref_data,
    input logic job_valid,
    output logic job_ready,
    input logic [5:0] qp,
    input logic [31:0] estimated_bins, bin_limit,
    output logic [10:0] orig_address0,
    output logic [12:0] recon_address0,
    output logic [6:0] rates_address0, syntax_address0, flags_address0, tree_address0,
    output logic orig_ce0, recon_ce0, rates_ce0, syntax_ce0, flags_ce0, tree_we0,
    input logic [31:0] orig_q0, recon_q0,
    input logic [63:0] rates_q0, syntax_q0,
    input logic [7:0] flags_q0,
    output logic [7:0] tree_d0,
    output logic result_valid, repair_required,
    output logic [63:0] bits, distortion,
    input logic repair_valid, repair_last,
    input logic [31:0] repair_data,
    output logic repair_ready,
    output logic out_valid, out_last,
    output logic [31:0] out_data,
    input logic out_ready
);
    typedef enum logic [3:0] {BORDER, REQUEST, LAUNCH, RUN, DRAIN, REPAIR, PUBLISH, FAULT} phase_t;
    phase_t phase;
    wire refs_error, rec_ready, decision_ready;
    wire done, bits_valid, dist_valid, wr_en, wr_ce;
    wire [31:0] status, wr_data;
    wire [10:0] wr_addr;
    wire [63:0] rate_out, dist_out;
    logic [5:0] q;
    logic [31:0] bin_count, cap;
    logic [10:0] length, rd, writes, sent;
    logic [31:0] samples[0:1535], word_q;
    logic pending, bad_write;
    wire read_next = phase==DRAIN && rd<length && (!pending || (out_ready && rec_ready));
    assign error = refs_error || phase==FAULT;
    assign job_ready = rst_n && phase==REQUEST && !error;
    assign out_valid = rst_n && rec_ready && !error &&
                       ((phase==DRAIN && pending) || (phase==REPAIR && repair_valid));
    assign out_data = phase==REPAIR ? repair_data : word_q;
    assign out_last = sent+1'b1==length;
    assign repair_ready = rst_n && !error && phase==REPAIR && rec_ready && out_ready;
    assign repair_required = phase==REPAIR;
    wire transfer = out_valid && out_ready;
    wire [13:0] area = ctu_w * ctu_h;

    ctu_refs refs (
        .clk,.rst_n,.frame_valid,.frame_ready,.frame_width,.frame_height,
        .ctu_x,.ctu_y,.ctu_w,.ctu_h,.ctu_done,.frame_done,.error(refs_error),
        .ref_valid,.ref_ready,.ref_comp,.ref_index,.ref_data,.ref_available,.ref_last,
        .rec_valid(transfer),.rec_ready,.rec_data(out_data),.rec_keep(4'hf),.rec_last(out_last),
        .decision_valid(phase==PUBLISH),.accept_ctu(1'b1),.decision_ready
    );
    cu_search kernel (
        .ap_clk(clk),.ap_rst(!rst_n),.ap_start(phase==LAUNCH),.ap_done(done),.ap_idle(),.ap_ready(),
        .width({25'd0,ctu_w}),.height({25'd0,ctu_h}),.qp({26'd0,q}),
        .estimated_bins(bin_count),.bin_limit(cap),.orig_address0,.orig_ce0,.orig_q0,
        .recon_address0,.recon_ce0,.recon_q0,.rates_address0,.rates_ce0,.rates_q0,
        .syntax_address0,.syntax_ce0,.syntax_q0,.flags_address0,.flags_ce0,.flags_q0,
        .tree_address0,.tree_ce0(),.tree_we0,.tree_d0,
        .raster_address0(wr_addr),.raster_ce0(wr_ce),.raster_we0(wr_en),.raster_d0(wr_data),
        .bits(rate_out),.bits_ap_vld(bits_valid),.distortion(dist_out),
        .distortion_ap_vld(dist_valid),.ap_return(status)
    );

    always_ff @(posedge clk) begin
        if (wr_en && wr_ce && wr_addr<1536) samples[wr_addr]<=wr_data;
        if (read_next) word_q<=samples[rd];
    end
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            phase<=BORDER;
            result_valid<=0;
            pending<=0;
        end else begin
            result_valid<=0;
            if (bits_valid) bits<=rate_out;
            if (dist_valid) distortion<=dist_out;
            if (wr_en && wr_ce) begin
                writes<=writes+1'b1;
                if (wr_addr!=writes || wr_addr>=length) bad_write<=1;
            end
            case (phase)
                BORDER: if (ref_valid && ref_ready && ref_last) phase<=REQUEST;
                REQUEST: if (job_valid && job_ready) begin
                    q<=qp;
                    bin_count<=estimated_bins;
                    cap<=bin_limit;
                    length<=area[13:2]+area[13:3];
                    writes<=0;
                    sent<=0;
                    rd<=0;
                    pending<=0;
                    bad_write<=0;
                    phase<=LAUNCH;
                end
                LAUNCH: phase<=RUN;
                RUN: if (done) begin
                    if (!bad_write && status==1 && writes==length) begin
                        phase<=DRAIN;
                        result_valid<=1;
                    end else if (status==2 && writes==0) begin
                        phase<=REPAIR;
                        result_valid<=1;
                    end else phase<=FAULT;
                end
                DRAIN, REPAIR: begin
                    if (read_next) begin
                        pending<=1;
                        rd<=rd+1'b1;
                    end
                    if (transfer) begin
                        sent<=sent+1'b1;
                        if (phase==REPAIR && repair_last!=out_last) phase<=FAULT;
                        else if (out_last) phase<=PUBLISH;
                    end
                end
                PUBLISH: if (decision_ready) phase<=BORDER;
                default: phase<=FAULT;
            endcase
        end
    end
endmodule
