// CTU syntax in coding order. The producer supplies spatial neighbours, MPMs
// and the selected tree. Context selection and binarization are local to RTL.
module cabac_ctu (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [63:0] s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    output logic [63:0] m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        protocol_error
);
    // Input command nibble (fpga/README.md). Other commands pass through
    // to cabac_coeff and cabac_syntax without changing their payload.
    localparam logic [3:0] CMD_CU_SPLIT = 4'h6,
                           CMD_LUMA_MODE = 4'h7,
                           CMD_CHROMA_MODE = 4'h8,
                           CMD_RQT_NODE = 4'h9,
                           CMD_SAO_MERGE = 4'hC,
                           CMD_SAO_OFFSETS = 4'hD,
                           CMD_PART_SIZE = 4'hE,
                           CMD_RESERVED = 4'hF;

    // Context group IDs from cabac_groups.svh.
    localparam logic [4:0] CTX_SPLIT = 0, CTX_PART_SIZE = 4,
                           CTX_LUMA = 6, CTX_CHROMA = 7,
                           CTX_CBF = 12, CTX_RQT_SPLIT = 13, CTX_SAO_MERGE = 22;

    typedef enum logic [3:0] {IDLE, LUMA_BITS, CHROMA_BITS, NODE, MERGE_UP,
                              SAO_ABS, SAO_SIGN, SAO_AUX} state_t;
    state_t state;
    logic [31:0] fields;
    logic [1:0] pu, last_pu, chroma_idx;
    logic [2:0] lengths [0:3];
    logic [4:0] codes [0:3];
    logic [1:0] step;
    logic [31:0] data;
    logic [3:0] kind;
    logic [5:0] mode;
    assign data = s_axis_tdata[31:0];
    assign kind = s_axis_tdata[63:60];
    assign mode = data[5:0];

    // For luma the command carries three most probable modes (MPMs).
    // Chroma reuses the first field for the luma mode of the first PU.
    logic [5:0] mpm0, mpm1, mpm2, luma_mode, rem_mode;
    logic match0, match1, match2, invalid_mpm;
    logic [2:0] luma_length;
    logic [4:0] luma_code;
    assign {mpm2, mpm1, mpm0} = data[23:6];
    assign luma_mode = data[11:6];
    assign match0 = mode == mpm0;
    assign match1 = mode == mpm1;
    assign match2 = mode == mpm2;
    assign invalid_mpm = mpm0 > 34 || mpm1 > 34 || mpm2 > 34 ||
                         mpm0 == mpm1 || mpm1 == mpm2 || mpm0 == mpm2;
    assign rem_mode = mode - 6'(mode > mpm0) - 6'(mode > mpm1) - 6'(mode > mpm2);

    // MPM indices 0, 1, 2 use codes 0, 10, 11. Other modes use their
    // five-bit rank after removing the three MPMs.
    always_comb begin
        luma_length = 5;
        luma_code = rem_mode[4:0];
        if (match0) begin
            luma_length = 1;
            luma_code = 0;
        end else if (match1 || match2) begin
            luma_length = 2;
            luma_code = match1 ? 2 : 3;
        end
    end

    // CU split uses the number of neighbours deeper than this CU.
    logic [5:0] split_ctx;
    logic invalid_rqt;
    assign split_ctx = 6'(data[5:3] > data[2:0]) + 6'(data[8:6] > data[2:0]);
    assign invalid_rqt = data[2:0] < 2 || data[2:0] > 6 || data[5:3] > 4 ||
                         (data[6] && (data[2:0] < 3 || data[2:0] > 5));

    // After IDLE the input may already carry a different command.
    // Multi-cycle states use the latched fields instead.
    logic sao_band, can_emit;
    logic [3:0] sao_offset, sao_abs;
    assign sao_band = fields[1:0] == 1;
    assign sao_offset = fields[8 + 4 * step +: 4];
    assign sao_abs = sao_offset[3] ? -sao_offset : sao_offset;
    assign can_emit = !m_axis_tvalid || m_axis_tready;
    assign s_axis_tready = rst_n && state == IDLE && can_emit;

    function automatic logic [63:0] ctx_bin(input logic [4:0] group_id,
                                            input logic [5:0] offset, input logic value);
        return {4'd2, 46'd0, group_id, value, 2'd0, offset};
    endfunction

    function automatic logic [63:0] ep(input logic [2:0] length, input logic [4:0] value);
        return {4'd1, 25'd0, length, 27'd0, value};
    endfunction

    // An explicit chroma candidate that duplicates the luma mode is
    // replaced with angular mode 34. Mode 36 derives chroma from luma.
    function automatic logic [5:0] chroma_candidate(input logic [5:0] candidate, luma);
        return candidate == luma ? 6'd34 : candidate;
    endfunction

    always_ff @(posedge clk) begin : encode
        if (!rst_n) begin
            state <= IDLE;
            m_axis_tvalid <= 0;
            m_axis_tdata <= 0;
            protocol_error <= 0;
            pu <= 0;
            step <= 0;
        end else if (can_emit) begin
            m_axis_tvalid <= 0;
            case (state)
                IDLE: if (s_axis_tvalid) begin
                    fields <= data;
                    step <= 0;
                    m_axis_tvalid <= 1;
                    case (kind)
                        CMD_CU_SPLIT: begin
                            m_axis_tdata <= ctx_bin(CTX_SPLIT, split_ctx, data[9]);
                        end
                        CMD_LUMA_MODE: begin
                            // Send all prev_intra_luma_pred_flags before any EP bits.
                            m_axis_tdata <= ctx_bin(CTX_LUMA, 0, match0 || match1 || match2);
                            lengths[pu] <= luma_length;
                            codes[pu] <= luma_code;
                            if (mode > 34 || invalid_mpm) protocol_error <= 1;
                            if (data[24]) begin
                                last_pu <= pu;
                                pu <= 0;
                                state <= LUMA_BITS;
                            end else if (pu == 3) protocol_error <= 1;
                            else pu <= pu + 1'b1;
                        end
                        CMD_CHROMA_MODE: begin
                            m_axis_tdata <= ctx_bin(CTX_CHROMA, 0, mode != 36);
                            if (mode != 36) begin
                                if      (mode == chroma_candidate( 0, luma_mode)) chroma_idx <= 0;
                                else if (mode == chroma_candidate(26, luma_mode)) chroma_idx <= 1;
                                else if (mode == chroma_candidate(10, luma_mode)) chroma_idx <= 2;
                                else if (mode == chroma_candidate( 1, luma_mode)) chroma_idx <= 3;
                                else protocol_error <= 1;
                                state <= CHROMA_BITS;
                            end
                        end
                        CMD_RQT_NODE: begin
                            // RQT split flag followed by eligible Cb, Cr, Y flags.
                            m_axis_tvalid <= data[6];
                            m_axis_tdata <= ctx_bin(CTX_RQT_SPLIT, 6'd5 - {3'd0, data[2:0]}, data[7]);
                            if (invalid_rqt) protocol_error <= 1;
                            state <= NODE;
                        end
                        CMD_SAO_MERGE: begin
                            m_axis_tvalid <= data[0];
                            m_axis_tdata <= ctx_bin(CTX_SAO_MERGE, 0, data[2]);
                            if (data[1] && !(data[0] && data[2])) state <= MERGE_UP;
                        end
                        CMD_SAO_OFFSETS: begin
                            // Nonzero SAO offsets are signed 4-bit values in class order.
                            m_axis_tvalid <= !data[2];
                            m_axis_tdata <= {4'd5, 58'd0, data[1:0]};
                            if (data[1:0] == 3) protocol_error <= 1;
                            else if (data[1:0] != 0) state <= SAO_ABS;
                        end
                        CMD_PART_SIZE: m_axis_tdata <= ctx_bin(CTX_PART_SIZE, 0, data[0]);
                        CMD_RESERVED: begin
                            protocol_error <= 1;
                            m_axis_tvalid <= 0;
                        end
                        default: m_axis_tdata <= s_axis_tdata;
                    endcase
                end
                LUMA_BITS: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= ep(lengths[pu], codes[pu]);
                    if (pu == last_pu) begin
                        pu <= 0;
                        state <= IDLE;
                    end else pu <= pu + 1'b1;
                end
                CHROMA_BITS: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= ep(2, {3'd0, chroma_idx});
                    state <= IDLE;
                end
                NODE: begin
                    if (step < 2) begin
                        m_axis_tvalid <= fields[2:0] >= 3 && fields[8 + int'(step)];
                        m_axis_tdata <= ctx_bin(CTX_CBF, 6'd5 + {3'd0, fields[5:3]}, fields[10 + int'(step)]);
                        step <= step + 1'b1;
                    end else begin
                        m_axis_tvalid <= !fields[7];
                        m_axis_tdata <= ctx_bin(CTX_CBF, 6'(fields[5:3] == 0), fields[12]);
                        state <= IDLE;
                    end
                end
                MERGE_UP: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= ctx_bin(CTX_SAO_MERGE, 0, fields[3]);
                    state <= IDLE;
                end
                SAO_ABS: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= {4'd3, 22'd0, 6'd7, 28'd0, sao_abs};
                    step <= step + 1'b1;
                    if (step == 3) state <= sao_band ? SAO_SIGN : SAO_AUX;
                end
                SAO_SIGN: begin
                    m_axis_tvalid <= sao_abs != 0;
                    m_axis_tdata <= ep(1, {4'd0, sao_offset[3]});
                    step <= step + 1'b1;
                    if (step == 3) state <= SAO_AUX;
                end
                SAO_AUX: begin
                    m_axis_tvalid <= sao_band || !fields[2];
                    m_axis_tdata <= ep(sao_band ? 5 : 2, fields[7:3]);
                    state <= IDLE;
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
