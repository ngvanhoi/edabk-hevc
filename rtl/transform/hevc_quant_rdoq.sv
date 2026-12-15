// Main 8-bit fixed-point RDOQ, flat scaling lists, integer static-rate model.
// Sequential implementation. Rate, distortion and level selection are staged.
// CG pruning, last-position selection and SDH use separate sweeps.
// This is deliberately independent of the live CABAC context RAM.
module hevc_quant_rdoq (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               cfg_valid,
    output logic               cfg_ready,
    input  logic        [2:0]  cfg_log2_size,
    input  logic        [1:0]  cfg_component,
    input  logic        [1:0]  cfg_scan,
    input  logic        [5:0]  cfg_qp,
    input  logic        [5:0]  cfg_effective_qp,
    input  logic        [2:0]  cfg_cbf_context,
    input  logic               cfg_sign_hiding,
    input  logic signed [31:0] s_axis_tdata,
    input  logic               s_axis_tvalid,
    input  logic               s_axis_tlast,
    output logic               s_axis_tready,
    output logic signed [15:0] m_axis_tdata,
    output logic               m_axis_tvalid,
    output logic               m_axis_tlast,
    input  logic               m_axis_tready,
    // Same semantics as quantIntRdoq: sum before sign-data-hiding adjustment.
    output logic        [31:0] abs_sum,
    output logic               protocol_error
);
    `include "cabac_tables.svh"

    // Preserve the numeric state codes used in waveform traces.
    typedef enum logic [5:0] {
        CONFIG, INIT_RATES, LOAD, LOAD_DRAIN, PRESCAN,
        GROUP_BEGIN, COEFFICIENT, GROUP_END, CLEAR_GROUP, LAST_BEGIN,
        LAST_GROUP, LAST_COEFF, APPLY_SIGN, SDH_BEGIN, SDH_CHECK,
        SDH_SEARCH, SDH_APPLY, SEND, GET_COEFF, SCALE, ROUND_LEVEL,
        GET_RATES, CANDIDATE_COST, CHOOSE_LEVEL, STORE_LEVEL, ZERO_COST, ZERO_LEVEL,
        INIT_LAST, LAST_ADDR, LAST_RATE, LAST_COMPARE,
        GROUP_COST, GROUP_DECIDE, PRESCAN_COMPARE,
        GROUP_CONTEXT, STATS_ADDR, GET_ERRORS, SQUARE_ERRORS,
        GROUP_SCALE, GROUP_ROUND, LAST_SCALE, LAST_COST, LAST_SUM
    } state_t;
    state_t state;

    // Base addresses in the static CABAC rate tables (see cabac_groups.svh).
    localparam int RATE_CBF = 28, RATE_SIG_GROUP = 42, RATE_SIG_COEFF = 46,
                   RATE_LAST_X = 90, RATE_LAST_Y = 120,
                   RATE_GREATER_ONE = 150, RATE_GREATER_TWO = 174;
    localparam int CONTEXT_COUNT = 202, INIT_LATENCY = 3;
    localparam logic signed [63:0] MAX_COST = 64'h1fffffffffffffff;
    localparam logic signed [63:0] MAX_SDH = 64'h7fffffffffffffff;

    // TU geometry and static quantization parameters.
    integer log2_n, ncoeff, scan_kind, channel, cbf_ctx;
    logic [5:0] qp;
    logic [3:0] last_shape;
    logic any_above_half;
    logic sign_hiding;
    integer qbits, qbits8, qscale, lambda_bit, sdh_weight;
    longint signed half_step, cap;

    // index counts raster samples. scan_pos counts scan positions.
    // cg and cg_addr index one 4x4 group in scan and raster order.
    integer index, scan_pos, last_pos, groups;
    logic [5:0] cg, last_cg, cg_addr; // At most 64 groups in a 32x32 TU.
    logic [63:0] significant_by_scan;
    logic omit_dc;
    longint signed group_base, group_delta, zero_base, kept_cg;
    integer pattern, ctx_set, c1, c2, c1_count, c2_count, rice;
    integer nz_before_dc, group_pos, first_nz, last_nz;
    integer end_pos; // Exclusive end in scan order. Zero selects an all-zero TU.
    logic last_group_seen, search_last_group;
    integer best_sdh_addr, final_change, search_n;
    logic parity;
    longint signed uncoded, base_cost, best_cost;
    longint signed stat_coded, stat_uncoded, stat_sig, stat_sig0, best_sdh_cost;

    logic negative [0:1023], above_half [0:1023];
    logic [30:0] scaled [0:1023];
    logic signed [15:0] levels [0:1023];

    // Last-position search uses the difference between the two costs.
    // Each active entry is written in STORE_LEVEL before the group is visited.
    longint signed cost_diff [0:1023], cost_sig [0:1023];
    longint signed last_diff, last_sig, last_adjustment;
    logic last_nonzero, last_gt_one;
    integer delta [0:1023], rate_up [0:1023], rate_down [0:1023], sig_delta [0:1023];
    // At most one context bin, < 2^18 * 5977 / 2^15 + 0.5 < 65536.
    // GROUP_DECIDE writes all groups before LAST_GROUP reads them.
    logic [15:0] cost_group [0:63];
    logic [63:0] sig_group;
    // Index both Q15 memories directly at every use. Wrapping these
    // reads in a function lost distinct read addresses in synthesis.
    integer rates0 [0:CONTEXT_COUNT - 1], rates1 [0:CONTEXT_COUNT - 1];
    logic [22:0] err_max, err_less, err_zero;
    logic [7:0] init_code;
    logic [6:0] init_model;
    logic signed [12:0] init_scaled;
    logic signed [12:0] slope, init_offset;
    assign slope = $signed({9'd0, init_code[7:4]}) * 13'sd5 - 13'sd45;
    assign init_offset = $signed({6'd0, init_code[3:0], 3'd0}) - 13'sd16;

    `include "coeff_context.svh"

    // A position costs at most 18 context bins plus 6 suffix bits, each
    // context rate is below 2^18. 23 by 13 bits fits a single DSP48E2.
    typedef logic [35:0] rate_product_t;
    function automatic rate_product_t scale_rate(input integer value);
        return value[22:0] * lambda_bit[12:0];
    endfunction

    function automatic longint signed round_rate(input rate_product_t value);
        return 64'(value[35:15]) + 64'(value[14]);
    endfunction

    // The product is capped below 2^31. With QBits >= 16 in Main,
    // the magnitude after normalizing to Q8 fits in 23 unsigned bits.
    function automatic logic [22:0] norm_error(input longint signed err);
        return 23'((err < 0 ? -err : err) >>> qbits8);
    endfunction

    // All candidate levels use the same context and Rice parameter.
    // The short code has three intervals of width 2^rice. In the long code
    // the variable part is twice floor(log2(level - boundary2)).
    typedef struct packed {
        logic [21:0] fixed_q15;
        logic [15:0] tail;
    } rate_parts_t;
    integer base_level, boundary1, boundary2, boundary3;
    integer greater1_rate0, greater1_rate1, greater2_rate0, greater2_rate1;
    integer fixed_one, fixed_two, short_rate, long_rate;
    rate_parts_t part_max, part_less, part_up, part_down;
    integer rate_plus, rate_minus_two, delta_max;

    function automatic rate_parts_t split_rate(input integer level);
        rate_parts_t parts;
        parts.tail = 0;
        if (level <= 0) parts.fixed_q15 = 0;
        else if (level < base_level)
            parts.fixed_q15 = level == 1 ? fixed_one[21:0] : fixed_two[21:0];
        else if (level < boundary3)
            parts.fixed_q15 = short_rate[21:0] + (level >= boundary2 ? 22'd65536 :
                                               (level >= boundary1 ? 22'd32768 : 22'd0));
        else begin
            parts.fixed_q15 = long_rate[21:0];
            parts.tail = 16'(level - boundary2);
        end
        return parts;
    endfunction

    function automatic integer join_rate(input rate_parts_t parts);
        integer length;
        length = 0;
        for (int k = 0; k < 16; k++)
            if (parts.tail[k]) length = k;
        return int'(parts.fixed_q15) + (length << 16);
    endfunction

    // Last-coordinate costs depend only on size, channel and the slice QP.
    // Accumulate each truncated unary prefix once, before loading the TU.
    integer last_x [0:9], last_y [0:9];
    integer prefix_x, prefix_y, last_bits;
    integer coeff_addr, one_ctx, abs_ctx, sig_ctx, max_level, selected_level, current_rate;
    integer rate_max, rate_less, sig0, sig1, change, sdh_sign;
    longint signed level_double, coded, sig_cost, cost0, cost1, raw_error;
    rate_product_t product0, product1, product_max, product_less;
    longint signed sig_cost0, sig_cost1, cost_max, cost_less;
    integer context_rate0, context_rate1;
    longint signed dist_max, dist_less, trial_max, trial_less, zero_trial;
    longint signed zero_cg, total;
    longint signed up, down, candidate_cost, weighted_delta;
    // One sign-hiding candidate per clock, in descending scan order.
    typedef struct packed {
        logic [9:0] addr;
        logic first, before_first, last, done;
        logic zero, one, sign_mismatch;
    } candidate_t;
    candidate_t lookup, fetched, weighted, costs, choice;
    logic [4:0] search_valid;
    integer level_error, up_in, down_in, sig_rate_in, up_rate, down_rate, sig_rate;
    logic [9:0] scan_map [0:1023];

    // One explicit read address per cycle, shared by all scan phases.
    // Keep this mux outside the clocked process. Reading the memory via
    // multiple calls to a function gave address 0 in the routed netlist.
    logic [9:0] scan_read, scan_data;
    always_comb begin
        case (state)
            PRESCAN_COMPARE, CLEAR_GROUP: scan_read = scan_pos[9:0] - 10'd1;
            GROUP_DECIDE: scan_read = {cg, 4'hf};
            SDH_BEGIN: scan_read = {cg, 4'd0};
            STATS_ADDR: scan_read = {cg, group_pos[3:0] + 4'd1};
            SDH_SEARCH: scan_read = {cg, search_n[3:0]};
            default: scan_read = scan_pos[9:0];
        endcase
    end
    assign scan_data = scan_map[scan_read];

    // A 4x4 coefficient group has the same outer (x,y) at all 16
    // positions. Form its raster index by concatenation instead of
    // multiplying a 32-bit coordinate on the scan-memory read path.
    logic [5:0] group_xy;
    assign group_xy = 6'(scan_xy(log2_n - 2, scan_kind, int'(cg)));

    // scaled[] contains nonnegative capped products. One Q8 shift
    // supplies both the zero-level error and the rounded maximum.
    logic [22:0] scaled_q8;
    assign scaled_q8 = level_double[30:8] >> (qbits8 - 8);

    assign cfg_ready = rst_n && state == CONFIG;
    assign s_axis_tready = rst_n && state == LOAD;
    assign m_axis_tvalid = rst_n && state == SEND;
    assign m_axis_tlast = m_axis_tvalid && index == ncoeff - 1;
    assign m_axis_tdata = levels[index];

    // Compute the capped product once on input. Delay the address and valid
    // with the data so input bubbles never create writes. Only the original
    // sign is needed for sign restoration and hiding after quantization.
    logic [31:0] input_abs;
    logic [46:0] scaled_input;
    logic [9:0] abs_addr, product_addr;
    logic abs_valid, product_valid, accept_sample;
    assign accept_sample = s_axis_tready && s_axis_tvalid;

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            abs_valid <= 0;
            product_valid <= 0;
            any_above_half <= 0;
        end else begin
            abs_valid <= accept_sample;
            product_valid <= abs_valid;
            if (accept_sample) begin
                negative[index] <= s_axis_tdata[31];
                input_abs <= s_axis_tdata[31] ? -s_axis_tdata : s_axis_tdata;
                abs_addr <= index[9:0];
            end
            if (abs_valid) begin
                scaled_input <= input_abs * qscale[14:0];
                product_addr <= abs_addr;
            end
            if (cfg_ready && cfg_valid) any_above_half <= 0;
            if (product_valid) begin
                if (scaled_input >= half_step[46:0]) any_above_half <= 1;
                scaled[product_addr] <= scaled_input > cap[46:0] ? cap[30:0] : scaled_input[30:0];
                above_half[product_addr] <= scaled_input >= half_step[46:0];
            end
        end
    end

    // Derive config values from the incoming TU. During CONFIG the registers
    // still describe the previous TU, including the cached QP and shape.
    logic invalid_config;
    logic [3:0] cfg_shape;
    integer cfg_log_n, cfg_qbits;
    longint signed cfg_half_step;

    always_comb begin
        invalid_config = cfg_log2_size < 2 || cfg_log2_size > 5 || cfg_component > 2 ||
                         cfg_scan > 2 || cfg_qp > 51 || cfg_effective_qp > 51 ||
                         cfg_cbf_context > 4;
        cfg_shape = {cfg_log2_size, cfg_component != 0};
        cfg_log_n = int'(cfg_log2_size);
        cfg_qbits = 21 - cfg_log_n + int'(cfg_effective_qp) / 6;
        cfg_half_step = 64'sd1 << (cfg_qbits - 1);
    end

    // The last-position tables are indexed by group, not raster coordinate.
    integer last_ctx, suffix_bits, x_group, y_group;
    always_comb begin
        last_ctx = last_prefix_context(log2_n, channel, index);
        suffix_bits = last_suffix_length(index) * 32768; // Q15
        x_group = last_group_idx(coeff_addr & ((1 << log2_n) - 1));
        y_group = last_group_idx(coeff_addr >> log2_n);
    end

    // The first coefficient in scan order is visited last. The next group's
    // context must include that coefficient before c1 is reset to one.
    logic first_in_group, discard_group;
    integer fixed_base, next_c1, group_ctx;
    always_comb begin
        fixed_base = 32768 + (base_level >= 2 ? greater1_rate1 : 0)
                           + (base_level == 3 ? greater2_rate1 : 0);
        first_in_group = scan_pos[3:0] == 0;
        next_c1 = c1;
        if (selected_level > 1) next_c1 = 0;
        else if (c1 < 3 && c1 > 0 && selected_level != 0) next_c1 = c1 + 1;

        group_ctx = RATE_SIG_GROUP + channel * 2 + int'(pattern != 0);
        discard_group = cg != 0 && cg < last_cg && sig_group[cg_addr] && zero_cg < kept_cg;
    end

    // Group 0 and the group containing the last coefficient have implicit flags.
    // Select the cost before the single write to the 64-entry cost RAM.
    logic keep_group;
    logic [15:0] group_flag_cost;
    always_comb begin
        keep_group = (cg == 0) || (sig_group[cg_addr] && !discard_group);
        group_flag_cost = 0;
        if (!keep_group) group_flag_cost = cost0[15:0];
        else if (cg != 0 && cg < last_cg) group_flag_cost = cost1[15:0];
    end

    // At either signed limit only a smaller magnitude is safe.
    function automatic logic signed [15:0] adjust_level(
        input logic signed [15:0] level,
        input logic is_negative,
        input integer requested_change
    );
        integer change_in_magnitude;
        change_in_magnitude = (level == 32767 || level == -32768) ? -1 : requested_change;
        return 16'(int'(level) + (is_negative ? -change_in_magnitude : change_in_magnitude));
    endfunction

    always_ff @(posedge clk) begin : engine
        if (!rst_n) begin
            state <= CONFIG;
            protocol_error <= 0;
            abs_sum <= 0;
            index <= 0;
            ncoeff <= 16;
            log2_n <= 2;
            qp <= 63; // No valid static rate table after reset.
        end else begin
            case (state)
                // 1. Configure the TU and refresh only the tables that changed.
                CONFIG: if (cfg_valid) begin
                    if (invalid_config) begin
                        protocol_error <= 1;
                    end else begin
                        log2_n <= cfg_log_n;
                        ncoeff <= 1 << (2 * cfg_log_n);
                        groups <= 1 << (cfg_log_n - 2);
                        scan_kind <= int'(cfg_scan);
                        channel <= int'(cfg_component != 0);
                        cbf_ctx <= int'(cfg_cbf_context) + (cfg_component != 0 ? 5 : 0);
                        sign_hiding <= cfg_sign_hiding;

                        qbits <= cfg_qbits;
                        qbits8 <= cfg_qbits - 8;
                        half_step <= cfg_half_step;
                        cap <= 64'sd2147483647 - cfg_half_step;
                        // Each row holds the scale, bit weight and SDH weight.
                        case (int'(cfg_effective_qp) % 6)
                            0: {qscale, lambda_bit, sdh_weight} <= {32'd26214, 32'd5977, 32'd2807};
                            1: {qscale, lambda_bit, sdh_weight} <= {32'd23302, 32'd5950, 32'd2820};
                            2: {qscale, lambda_bit, sdh_weight} <= {32'd20560, 32'd5836, 32'd2875};
                            3: {qscale, lambda_bit, sdh_weight} <= {32'd18396, 32'd5887, 32'd2850};
                            4: {qscale, lambda_bit, sdh_weight} <= {32'd16384, 32'd5883, 32'd2852};
                            default: {qscale, lambda_bit, sdh_weight} <= {32'd14564, 32'd5857, 32'd2865};
                        endcase
                        sig_group <= '0;
                        index <= 0;
                        abs_sum <= 0;

                        // Only slice QP changes the static rates. X/Y prefix costs
                        // also depend on size and channel (Cb and Cr share them).
                        qp <= cfg_qp;
                        last_shape <= cfg_shape;
                        if (qp != cfg_qp) state <= INIT_RATES;
                        else if (last_shape == cfg_shape) state <= LOAD;
                        else begin
                            prefix_x <= 0;
                            prefix_y <= 0;
                            state <= INIT_LAST;
                        end
                    end
                end
                INIT_RATES: begin
                    // ROM, linear QP mapping, clipping, Q15 lookup. Drain the
                    // three pipeline registers before using initialized rates.
                    init_code <= init_value(index[7:0]);
                    init_scaled <= ((slope * $signed({7'd0, qp})) >>> 4) + init_offset;
                    if (init_scaled < 1) init_model <= 7'd124;
                    else if (init_scaled > 126) init_model <= 7'd125;
                    else if (init_scaled >= 64) init_model <= {init_scaled[5:0], 1'b1};
                    else init_model <= {~init_scaled[5:0], 1'b0};
                    if (index >= INIT_LATENCY) begin
                        rates0[index - INIT_LATENCY] <= entropy_q15(int'(init_model));
                        rates1[index - INIT_LATENCY] <= entropy_q15(int'(init_model) ^ 1);
                    end
                    if (index == CONTEXT_COUNT + INIT_LATENCY - 1) begin
                        index <= 0;
                        prefix_x <= 0;
                        prefix_y <= 0;
                        state <= INIT_LAST;
                    end else index <= index + 1;
                end
                INIT_LAST: begin
                    if (index == last_group_idx((1 << log2_n) - 1)) begin
                        last_x[index] <= prefix_x + suffix_bits;
                        last_y[index] <= prefix_y + suffix_bits;
                        index <= 0;
                        state <= LOAD;
                    end else begin
                        last_x[index] <= prefix_x + suffix_bits + rates0[RATE_LAST_X + last_ctx];
                        last_y[index] <= prefix_y + suffix_bits + rates0[RATE_LAST_Y + last_ctx];
                        prefix_x <= prefix_x + rates1[RATE_LAST_X + last_ctx];
                        prefix_y <= prefix_y + rates1[RATE_LAST_Y + last_ctx];
                        index <= index + 1;
                    end
                end

                // 2. Load in raster order, then find the last candidate in scan order.
                LOAD: if (s_axis_tvalid) begin
                    scan_map[index] <= 10'(coeff_scan(log2_n, scan_kind, index));
                    levels[index] <= 0;
                    if (s_axis_tlast != (index == ncoeff - 1)) begin
                        protocol_error <= 1;
                        state <= CONFIG;
                    end else if (index == ncoeff - 1) begin
                        scan_pos <= ncoeff - 1;
                        state <= LOAD_DRAIN;
                    end else index <= index + 1;
                end
                LOAD_DRAIN: if (product_valid && int'(product_addr) == ncoeff - 1) state <= PRESCAN;
                PRESCAN: begin
                    // LOAD has already cleared levels[] and captured every
                    // threshold test, including the final product on drain.
                    if (!any_above_half) begin
                        index <= 0;
                        state <= SEND;
                    end else begin
                        coeff_addr <= int'(scan_data);
                        state <= PRESCAN_COMPARE;
                    end
                end
                PRESCAN_COMPARE: begin
                    if (above_half[coeff_addr]) begin
                        last_pos <= scan_pos;
                        last_cg <= scan_pos[9:4];
                        cg <= scan_pos[9:4];
                        ctx_set <= context_set(int'(scan_pos[9:4]), 0);
                        c1 <= 1;
                        c2 <= 0;
                        c1_count <= 0;
                        c2_count <= 0;
                        rice <= 0;
                        base_cost <= 0;
                        uncoded <= 0;
                        state <= GROUP_BEGIN;
                    end else if (scan_pos == 0) begin
                        index <= 0;
                        state <= SEND;
                    end else begin
                        coeff_addr <= int'(scan_data);
                        scan_pos <= scan_pos - 1;
                    end
                end

                // 3. Visit groups in reverse order and pick a level per coefficient.
                GROUP_BEGIN: begin
                    case (log2_n)
                        5: cg_addr <= group_xy;
                        4: cg_addr <= {2'b0, group_xy[4:3], group_xy[1:0]};
                        3: cg_addr <= {4'b0, group_xy[3], group_xy[0]};
                        default: cg_addr <= 0;
                    endcase
                    state <= GROUP_CONTEXT;
                end
                GROUP_CONTEXT: begin
                    pattern <= group_pattern(int'(cg_addr), groups, log2_n, sig_group);
                    nz_before_dc <= 0;
                    stat_coded <= 0;
                    stat_uncoded <= 0;
                    stat_sig <= 0;
                    stat_sig0 <= 0;
                    scan_pos <= cg == last_cg ? last_pos : cg * 16 + 15;
                    state <= COEFFICIENT;
                end
                COEFFICIENT: begin
                    coeff_addr <= int'(scan_data);
                    one_ctx <= 4 * ctx_set + c1;
                    abs_ctx <= ctx_set + c2;
                    state <= GET_COEFF;
                end
                GET_COEFF: begin
                    level_double <= 64'(scaled[coeff_addr]);
                    sig_ctx <= sig_context(coeff_addr, pattern);
                    base_level <= c1_count < 8 ? 2 + int'(c2_count < 1) : 1;
                    greater1_rate0 <= rates0[RATE_GREATER_ONE + one_ctx];
                    greater1_rate1 <= rates1[RATE_GREATER_ONE + one_ctx];
                    greater2_rate0 <= rates0[RATE_GREATER_TWO + abs_ctx];
                    greater2_rate1 <= rates1[RATE_GREATER_TWO + abs_ctx];
                    state <= SCALE;
                end
                SCALE: begin
                    // cap + half_step = INT32_MAX, qbits >= 16.
                    err_zero <= scaled_q8;
                    max_level <= int'(scaled_q8[22:8]) + int'(scaled_q8[7]);
                    sig0 <= scan_pos == last_pos ? 0 : rates0[RATE_SIG_COEFF + sig_ctx];
                    sig1 <= scan_pos == last_pos ? 0 : rates1[RATE_SIG_COEFF + sig_ctx];
                    boundary1 <= base_level + (1 << rice);
                    boundary2 <= base_level + (2 << rice);
                    boundary3 <= base_level + (3 << rice);
                    fixed_one <= 32768 + greater1_rate0;
                    fixed_two <= 32768 + greater1_rate1 + greater2_rate0;
                    short_rate <= fixed_base + ((1 + rice) << 15);
                    long_rate <= fixed_base + ((4 - rice) << 15);
                    state <= ROUND_LEVEL;
                end
                ROUND_LEVEL: begin
                    product0 <= scale_rate(sig0);
                    product1 <= scale_rate(sig1);
                    raw_error <= level_double - (64'(max_level) << qbits);
                    part_max <= split_rate(max_level);
                    part_less <= split_rate(max_level - 1);
                    part_up <= split_rate(max_level + 1);
                    part_down <= split_rate(max_level - 2);
                    // Below the half step only level zero is legal. Keep
                    // its distortion, significance and SDH costs exact.
                    if (max_level == 0) begin
                        state <= ZERO_COST;
                    end else state <= GET_RATES;
                end
                ZERO_COST: begin
                    sig_cost <= round_rate(product0);
                    cost0 <= err_zero * err_zero;
                    state <= ZERO_LEVEL;
                end
                ZERO_LEVEL: begin
                    selected_level <= 0;
                    coded <= cost0 + sig_cost;
                    uncoded <= uncoded + cost0;
                    state <= STORE_LEVEL;
                end
                GET_RATES: begin
                    sig_cost0 <= round_rate(product0);
                    sig_cost1 <= round_rate(product1);
                    rate_max <= join_rate(part_max);
                    rate_less <= join_rate(part_less);
                    rate_plus <= join_rate(part_up);
                    rate_minus_two <= join_rate(part_down);
                    delta_max <= int'(raw_error >>> qbits8);
                    state <= GET_ERRORS;
                end
                GET_ERRORS: begin
                    product_max <= scale_rate(rate_max);
                    product_less <= scale_rate(rate_less);
                    err_max <= norm_error(raw_error);
                    err_less <= 23'(delta_max + 256);
                    state <= SQUARE_ERRORS;
                end
                SQUARE_ERRORS: begin
                    cost_max <= round_rate(product_max);
                    cost_less <= round_rate(product_less);
                    dist_max <= err_max * err_max;
                    dist_less <= err_less * err_less;
                    cost0 <= err_zero * err_zero;
                    state <= CANDIDATE_COST;
                end
                CANDIDATE_COST: begin
                    trial_max <= dist_max + cost_max + sig_cost1;
                    trial_less <= dist_less + cost_less + sig_cost1;
                    zero_trial <= (scan_pos != last_pos && max_level < 3) ? cost0 + sig_cost0 : MAX_COST;
                    uncoded <= uncoded + cost0;
                    state <= CHOOSE_LEVEL;
                end
                CHOOSE_LEVEL: begin
                    // Strict comparisons preserve the C++ tie order: 0, max, max-1.
                    // Compare all three pairs in parallel. Do not feed
                    // the winning 64-bit cost into a second comparator.
                    if (max_level >= 2 && trial_less < trial_max && trial_less < zero_trial) begin
                        selected_level <= max_level - 1;
                        coded <= trial_less;
                        sig_cost <= sig_cost1;
                        current_rate <= rate_less;
                    end else if (trial_max < zero_trial) begin
                        selected_level <= max_level;
                        coded <= trial_max;
                        sig_cost <= sig_cost1;
                        current_rate <= rate_max;
                    end else begin
                        selected_level <= 0;
                        coded <= zero_trial;
                        sig_cost <= sig_cost0;
                    end
                    state <= STORE_LEVEL;
                end
                STORE_LEVEL: begin
                    // Scan backwards, so position 0 finishes this group.
                    cost_diff[scan_pos] <= cost0 - coded;
                    cost_sig[scan_pos] <= sig_cost;
                    sig_delta[coeff_addr] <= sig1 - sig0;
                    // Moving down one level adds exactly 256 in Q8.
                    if (selected_level > 0) begin
                        delta[coeff_addr] <= selected_level == max_level ? delta_max : delta_max + 256;
                        rate_up[coeff_addr] <= (selected_level == max_level ? rate_plus : rate_max) - current_rate;
                        rate_down[coeff_addr] <= (selected_level == max_level ? rate_less : rate_minus_two) - current_rate;
                    end else begin
                        delta[coeff_addr] <= int'(err_zero);
                        rate_up[coeff_addr] <= greater1_rate0;
                        rate_down[coeff_addr] <= 0;
                    end
                    levels[coeff_addr] <= 16'(selected_level);
                    base_cost <= base_cost + coded;
                    // The next context depends on the chosen level, so
                    // update it in parallel with this coefficient's stores.
                    if (first_in_group && scan_pos > 0) begin
                        ctx_set <= context_set((scan_pos - 1) >> 4, int'(next_c1 == 0));
                        c1 <= 1;
                        c2 <= 0;
                        c1_count <= 0;
                        c2_count <= 0;
                        rice <= 0;
                    end else begin
                        c1 <= next_c1;
                        if (selected_level >= base_level && selected_level > (3 << rice) && rice < 4)
                            rice <= rice + 1;
                        if (selected_level >= 1) c1_count <= c1_count + 1;
                        if (selected_level > 1) begin
                            if (c2 < 2) c2 <= c2 + 1;
                            c2_count <= c2_count + 1;
                        end
                    end
                    stat_sig <= stat_sig + sig_cost;
                    if (first_in_group) stat_sig0 <= sig_cost;
                    if (selected_level != 0) begin
                        sig_group[cg_addr] <= 1;
                        stat_coded <= stat_coded + (coded - sig_cost);
                        stat_uncoded <= stat_uncoded + cost0;
                        if (!first_in_group) nz_before_dc <= nz_before_dc + 1;
                    end
                    if (first_in_group) state <= GROUP_END;
                    else begin
                        scan_pos <= scan_pos - 1;
                        state <= COEFFICIENT;
                    end
                end

                // 4. Compare the cost of keeping the group with clearing all 16 levels.
                GROUP_END: begin
                    // Removing the inferred DC significance cost subtracts
                    // stat_sig0 from both base_cost and stat_sig. It cancels
                    // in their difference, independent of the keep decision.
                    group_base <= base_cost - stat_sig;
                    group_delta <= stat_uncoded - stat_coded;
                    omit_dc <= cg != 0 && cg < last_cg && sig_group[cg_addr] && nz_before_dc == 0;
                    context_rate0 <= rates0[group_ctx];
                    context_rate1 <= rates1[group_ctx];
                    state <= GROUP_SCALE;
                end
                GROUP_SCALE: begin
                    zero_base <= group_base + group_delta;
                    if (omit_dc) base_cost <= base_cost - stat_sig0;
                    product0 <= scale_rate(context_rate0);
                    product1 <= scale_rate(context_rate1);
                    state <= GROUP_ROUND;
                end
                GROUP_ROUND: begin
                    cost0 <= round_rate(product0);
                    cost1 <= round_rate(product1);
                    state <= GROUP_COST;
                end
                GROUP_COST: begin
                    // Keep adders out of the comparator in GROUP_DECIDE.
                    zero_cg <= zero_base + cost0;
                    kept_cg <= base_cost + cost1;
                    state <= GROUP_DECIDE;
                end
                GROUP_DECIDE: begin
                    coeff_addr <= int'(scan_data);
                    // Raster order feeds neighbours. Scan order feeds the last-position search.
                    sig_group[cg_addr] <= keep_group;
                    significant_by_scan[cg] <= keep_group;
                    cost_group[cg] <= group_flag_cost;

                    if (cg != 0) begin
                        if (!sig_group[cg_addr]) base_cost <= group_base + cost0;
                        else if (discard_group) base_cost <= zero_cg;
                        else if (cg < last_cg) base_cost <= kept_cg;
                    end

                    if (discard_group) begin
                        scan_pos <= cg * 16 + 15;
                        state <= CLEAR_GROUP;
                    end else if (cg == 0) state <= LAST_BEGIN;
                    else begin
                        cg <= cg - 1'b1;
                        state <= GROUP_BEGIN;
                    end
                end
                CLEAR_GROUP: begin
                    // Prefetch the next address while clearing this entry.
                    levels[coeff_addr] <= 0;
                    coeff_addr <= int'(scan_data);
                    if (first_in_group) begin
                        cg <= cg - 1'b1;
                        state <= GROUP_BEGIN;
                    end else scan_pos <= scan_pos - 1;
                end

                // 5. Search for the best final nonzero position across kept groups.
                LAST_BEGIN: begin
                    context_rate0 <= rates0[RATE_CBF + cbf_ctx];
                    context_rate1 <= rates1[RATE_CBF + cbf_ctx];
                    state <= LAST_SCALE;
                end
                LAST_SCALE: begin
                    product0 <= scale_rate(context_rate0);
                    product1 <= scale_rate(context_rate1);
                    state <= LAST_COST;
                end
                LAST_COST: begin
                    best_cost <= uncoded + round_rate(product0);
                    base_cost <= base_cost + round_rate(product1);
                    end_pos <= 0;
                    cg <= last_cg;
                    state <= LAST_GROUP;
                end
                LAST_GROUP: begin
                    base_cost <= base_cost - 64'(cost_group[cg]);
                    if (significant_by_scan[cg]) begin
                        scan_pos <= cg == last_cg ? last_pos : cg * 16 + 15;
                        state <= LAST_COEFF;
                    end else if (cg == 0) begin
                        scan_pos <= 0;
                        state <= APPLY_SIGN;
                    end else cg <= cg - 1'b1;
                end
                LAST_COEFF: begin
                    coeff_addr <= int'(scan_data);
                    state <= LAST_ADDR;
                end
                LAST_ADDR: begin
                    // Read the level alongside its costs. Do not put the
                    // distributed level RAM in series with the 64-bit adder.
                    last_nonzero <= levels[coeff_addr] != 0;
                    last_gt_one <= levels[coeff_addr] > 1;
                    last_diff <= cost_diff[scan_pos];
                    last_sig <= cost_sig[scan_pos];
                    // A vertical scan exchanges the two coordinates.
                    if (scan_kind == 2) last_bits <= last_x[y_group] + last_y[x_group];
                    else last_bits <= last_x[x_group] + last_y[y_group];
                    state <= LAST_RATE;
                end
                LAST_RATE: begin
                    product0 <= scale_rate(last_bits);
                    state <= LAST_SUM;
                end
                LAST_SUM: begin
                    total <= base_cost + round_rate(product0) - last_sig;
                    last_adjustment <= last_nonzero ? last_diff : -last_sig;
                    state <= LAST_COMPARE;
                end
                LAST_COMPARE: begin
                    if (last_nonzero && total < best_cost) begin
                        end_pos <= scan_pos + 1;
                        best_cost <= total;
                    end
                    if (last_gt_one) state <= APPLY_SIGN;
                    else begin
                        base_cost <= base_cost + last_adjustment;
                        if (!first_in_group) begin
                            scan_pos <= scan_pos - 1;
                            state <= LAST_COEFF;
                        end else if (cg != 0) begin
                            cg <= cg - 1'b1;
                            state <= LAST_GROUP;
                        end else begin
                            scan_pos <= 0;
                            state <= APPLY_SIGN;
                        end
                    end
                end

                // 6. Restore signs, then optionally hide one sign per group (SDH).
                APPLY_SIGN: begin
                    // Groups above last_cg have never been written after LOAD.
                    cg <= last_cg;
                    last_group_seen <= 0;
                    state <= SDH_BEGIN;
                end
                SDH_BEGIN: begin
                    group_pos <= 0;
                    first_nz <= 16;
                    last_nz <= -1;
                    parity <= 0;
                    coeff_addr <= int'(scan_data);
                    state <= STATS_ADDR;
                end
                STATS_ADDR: begin
                    // Restore signs and collect the group statistics in a
                    // single pass. Negating a level preserves its low bit.
                    if (cg * 16 + group_pos < end_pos) begin
                        abs_sum <= abs_sum + 32'(levels[coeff_addr]);
                        if (negative[coeff_addr]) levels[coeff_addr] <= -levels[coeff_addr];
                        if (levels[coeff_addr] != 0) begin
                            if (first_nz == 16) begin
                                first_nz <= group_pos;
                                sdh_sign <= int'(negative[coeff_addr]);
                            end
                            last_nz <= group_pos;
                            parity <= parity ^ levels[coeff_addr][0];
                        end
                    end else levels[coeff_addr] <= 0;
                    if (group_pos == 15) state <= SDH_CHECK;
                    else begin
                        coeff_addr <= int'(scan_data);
                        group_pos <= group_pos + 1;
                    end
                end
                SDH_CHECK: begin
                    // Scanning from the end, only the first nonempty group
                    // must stop at last_nz. Earlier groups may use all 16 slots.
                    if (last_nz >= 0) last_group_seen <= 1;
                    if (sign_hiding && last_nz - first_nz >= 4 && sdh_sign != int'(parity)) begin
                        search_last_group <= !last_group_seen;
                        search_n <= last_group_seen ? 15 : last_nz;
                        best_sdh_cost <= MAX_SDH;
                        best_sdh_addr <= -1;
                        final_change <= 0;
                        search_valid <= 0;
                        state <= SDH_SEARCH;
                    end else if (cg == 0) begin
                        index <= 0;
                        state <= SEND;
                    end else begin
                        cg <= cg - 1'b1;
                        state <= SDH_BEGIN;
                    end
                end
                SDH_SEARCH: begin
                    search_valid <= {search_valid[3:0], search_n >= 0};
                    if (search_n >= 0) begin
                        lookup.addr <= scan_data;
                        lookup.first <= search_n == first_nz;
                        lookup.before_first <= search_n < first_nz;
                        lookup.last <= search_last_group && last_nz == search_n;
                        lookup.done <= search_n == 0;
                        search_n <= search_n - 1;
                    end
                    // Read, weight, price, choose a direction, then update the minimum.
                    // The validity bits advance with the corresponding candidate.
                    if (search_valid[0]) begin
                        level_error <= delta[lookup.addr];
                        up_in <= rate_up[lookup.addr];
                        down_in <= rate_down[lookup.addr];
                        sig_rate_in <= sig_delta[lookup.addr];
                        fetched.addr <= lookup.addr;
                        fetched.first <= lookup.first;
                        fetched.before_first <= lookup.before_first;
                        fetched.last <= lookup.last;
                        fetched.done <= lookup.done;
                        fetched.zero <= levels[lookup.addr] == 0;
                        fetched.one <= levels[lookup.addr] == 1 || levels[lookup.addr] == -1;
                        fetched.sign_mismatch <= int'(negative[lookup.addr]) != sdh_sign;
                    end
                    if (search_valid[1]) begin
                        weighted_delta <= 64'(sdh_weight) * 64'(level_error);
                        up_rate <= up_in;
                        down_rate <= down_in;
                        sig_rate <= sig_rate_in;
                        weighted <= fetched;
                    end
                    if (search_valid[2]) begin
                        // Zero levels have a nonnegative delta by construction.
                        up <= 64'(up_rate) - weighted_delta +
                            (weighted.zero ? 64'sd32768 + 64'(sig_rate) : 64'sd0);
                        down <= 64'(down_rate) + weighted_delta -
                              (weighted.one ? 64'(sig_rate) : 64'sd0) -
                              (weighted.last && weighted.one ? 64'sd131072 : 64'sd0);
                        costs <= weighted;
                    end
                    if (search_valid[3]) begin
                        if (costs.zero || up < down) begin
                            change <= 1;
                            candidate_cost <= costs.zero && costs.before_first && costs.sign_mismatch ? MAX_SDH : up;
                        end else begin
                            change <= -1;
                            candidate_cost <= costs.first && costs.one ? MAX_SDH : down;
                        end
                        choice <= costs;
                    end
                    if (search_valid[4]) begin
                        if (candidate_cost < best_sdh_cost) begin
                            best_sdh_cost <= candidate_cost;
                            final_change <= change;
                            best_sdh_addr <= int'(choice.addr);
                        end
                        if (choice.done) state <= SDH_APPLY;
                    end
                end
                SDH_APPLY: begin
                    if (best_sdh_addr < 0) protocol_error <= 1;
                    else levels[best_sdh_addr] <= adjust_level(levels[best_sdh_addr], negative[best_sdh_addr], final_change);
                    if (cg == 0) begin
                        index <= 0;
                        state <= SEND;
                    end else begin
                        cg <= cg - 1'b1;
                        state <= SDH_BEGIN;
                    end
                end

                SEND: if (m_axis_tready) begin
                    if (index == ncoeff - 1) state <= CONFIG;
                    else index <= index + 1;
                end
                default: state <= CONFIG;
            endcase
        end
    end
endmodule
