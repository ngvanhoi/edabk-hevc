// Synchronous ROM with a ready/valid interface. Keep the current word on
// stalls. Each instance has an independent cursor including both TQ outputs.
module bist_rom #(
    parameter int W = 16, N = 16,
    parameter string FILE_NAME = ""
) (
    input  logic           clk,
    input  logic           rst_n,
    input  logic           ready,
    output logic           valid,
    output logic           done,
    output logic [W - 1:0] data
);
    logic [W - 1:0] mem [0:N - 1];
    localparam int AW = $clog2(N);
    logic [AW - 1:0] index;
    logic last, last_address;
    assign last_address = index == AW'(N - 1);
    initial $readmemh(FILE_NAME, mem);

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            index <= 0;
            valid <= 0;
            done <= 0;
            last <= 0;
        end else if (valid && ready && last) begin
            valid <= 0;
            done <= 1;
        end else if (!done && (!valid || ready)) begin
            data <= mem[index];
            last <= last_address;
            if (!last_address) index <= index + 1'b1;
            valid <= 1;
        end
    end
endmodule

// Run two independent known-answer tests. The CABAC commands are the final
// CTU decisions, not an arbitrary sequence of TQ search candidates.
module hevc_bist (
    input  logic  clk,
    input  logic  rst_n,
    output logic  tq_pass,
    output logic  cabac_pass,
    output logic  failed
);
    `include "bist_sizes.svh"
    logic [57:0] cfg;
    logic [16:0] sample, level_ref, residual_ref, level_out, residual_out;
    logic [31:0] sum, sum_ref;
    logic [63:0] cmd;
    logic [8:0] byte_out, byte_ref;
    logic cfg_valid, cfg_ready, cfg_done;
    logic sample_valid, sample_ready, sample_done;
    logic level_valid, level_expected, level_done;
    logic residual_valid, residual_expected, residual_done;
    logic cmd_valid, cmd_ready, cmd_done;
    logic byte_valid, byte_expected, byte_done;
    logic tq_error, cabac_error, tq_bad, cabac_bad;
    logic level_mismatch, residual_mismatch, byte_mismatch, timeout;
    logic [19:0] timer;

    // Input ROMs advance when the DUT accepts a word.
    bist_rom #(.W(58), .N(CONFIG_WORDS), .FILE_NAME("config.mem")) cfg_rom (
        .clk, .rst_n, .ready(cfg_ready), .valid(cfg_valid), .done(cfg_done), .data(cfg)
    );
    bist_rom #(.W(17), .N(SOURCE_WORDS), .FILE_NAME("source.mem")) sample_rom (
        .clk, .rst_n, .ready(sample_ready), .valid(sample_valid), .done(sample_done), .data(sample)
    );
    bist_rom #(.W(64), .N(COMMAND_WORDS), .FILE_NAME("command.mem")) cmd_rom (
        .clk, .rst_n, .ready(cmd_ready), .valid(cmd_valid), .done(cmd_done), .data(cmd)
    );

    // Each output is always ready. Advance its reference on valid only.
    // The top bit of every reference word is TLAST.
    bist_rom #(.W(17), .N(LEVEL_WORDS), .FILE_NAME("level.mem")) q_rom (
        .clk, .rst_n, .ready(level_valid), .valid(level_expected),
        .done(level_done), .data(level_ref)
    );
    bist_rom #(.W(17), .N(RESIDUAL_WORDS), .FILE_NAME("residual.mem")) r_rom (
        .clk, .rst_n, .ready(residual_valid), .valid(residual_expected),
        .done(residual_done), .data(residual_ref)
    );
    bist_rom #(.W(9), .N(PAYLOAD_WORDS), .FILE_NAME("payload.mem")) bytes_rom (
        .clk, .rst_n, .ready(byte_valid), .valid(byte_expected),
        .done(byte_done), .data(byte_ref)
    );

    hevc_tq_top tq (
        .clk, .rst_n, .cfg_valid, .cfg_ready, .cfg_log2_size(cfg[25:23]),
        .cfg_component(cfg[22:21]), .cfg_qp(cfg[20:15]), .cfg_effective_qp(cfg[14:9]),
        .cfg_scan(cfg[8:7]), .cfg_cbf_context(cfg[6:4]), .cfg_sign_hiding(cfg[3]),
        .cfg_skip(cfg[2]), .cfg_rotate(cfg[1]), .cfg_dst(cfg[0]),
        .s_axis_tdata(sample[15:0]), .s_axis_tlast(sample[16]),
        .s_axis_tvalid(sample_valid), .s_axis_tready(sample_ready),
        .m_level_tdata(level_out[15:0]), .m_level_tlast(level_out[16]),
        .m_level_tvalid(level_valid), .m_level_tready(1'b1),
        .m_residual_tdata(residual_out[15:0]), .m_residual_tlast(residual_out[16]),
        .m_residual_tvalid(residual_valid), .m_residual_tready(1'b1), .abs_sum(sum), .protocol_error(tq_error)
    );

    cabac_tile_top cabac (
        .clk, .rst_n, .s_axis_tdata(cmd), .s_axis_tvalid(cmd_valid), .s_axis_tready(cmd_ready),
        .m_axis_tdata(byte_out[7:0]), .m_axis_tlast(byte_out[8]), .m_axis_tvalid(byte_valid),
        .m_axis_tready(1'b1), .protocol_error(cabac_error)
    );

    assign level_mismatch = level_valid &&
                            (!level_expected || level_out != level_ref || sum != sum_ref);
    assign residual_mismatch = residual_valid &&
                               (!residual_expected || residual_out != residual_ref);
    assign byte_mismatch = byte_valid && (!byte_expected || byte_out != byte_ref);
    assign timeout = &timer;

    // Errors stay asserted until reset. Keep the registered pass/fail latency.
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            tq_bad <= 0;
            cabac_bad <= 0;
            timer <= 0;
            failed <= 0;
            tq_pass <= 0;
            cabac_pass <= 0;
        end else begin
            if (cfg_valid && cfg_ready) sum_ref <= cfg[57:26];
            if (tq_error || level_mismatch || residual_mismatch) tq_bad <= 1;
            if (cabac_error || byte_mismatch) cabac_bad <= 1;
            tq_pass <= cfg_done && sample_done && level_done && residual_done && !tq_bad;
            cabac_pass <= cmd_done && byte_done && !cabac_bad;

            if (!timeout) timer <= timer + 1'b1;
            if (tq_bad || cabac_bad || (timeout && !(tq_pass && cabac_pass))) failed <= 1;
        end
    end
endmodule
