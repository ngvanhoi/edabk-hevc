// Expand a coded Main 4:2:0 transform block into syntax tokens. The input
// contains signed raster levels, not significance flags or precomputed bins.
module cabac_coeff (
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
    localparam logic [3:0] CMD_TB = 4'hA, CMD_LEVEL = 4'hB;
    // Group IDs in cabac_groups.svh, distinct from positions in the TU.
    localparam int CTX_SIG_GROUP = 15, CTX_SIG_COEFF = 16,
                   CTX_LAST_X = 17, CTX_LAST_Y = 18,
                   CTX_GREATER_ONE = 19, CTX_GREATER_TWO = 20, CTX_SKIP = 24;

    typedef enum logic [4:0] {
        IDLE, PRIME, COORDS, LAST_X, LAST_Y, SUFFIX_X, SUFFIX_Y,
        GROUP_ADDR, GROUP, SIG, LEVEL_BEGIN, ONE, TWO, SIGNS, REMAIN, NEXT_GROUP
    } state_t;
    state_t state;
    logic [15:0] magnitudes [0:15];
    logic [15:0] signs;
    logic [63:0] sig_group;
    logic hide, first_two;
    integer log2_n, scan_kind, channel, groups;
    integer scan_pos, last_pos, group_index, pattern, coord_x, coord_y, prefix;
    integer group_id;
    integer nz, first_nz, last_nz, ctx_set, c1, first_c2, idx, rice;
    `include "coeff_context.svh"

    function automatic logic [63:0] flag(input integer ctx_id, offset, input logic value);
        return {4'd2, 46'd0, ctx_id[4:0], value, 2'd0, offset[5:0]};
    endfunction

    function automatic logic [63:0] bits_ep(input integer length, value);
        return {4'd1, 22'd0, length[5:0], value};
    endfunction

    function automatic integer group_of(input integer raster);
        return ((raster >> (log2_n + 2)) << (log2_n - 2)) + ((raster >> 2) & (groups - 1));
    endfunction

    function automatic integer scan_for_mode(input logic [2:0] size_log,
                                              input logic chroma, input logic [5:0] mode);
        if (size_log > (chroma ? 2 : 3)) return 0;
        if (mode >= 22 && mode <= 30) return 1;
        if (mode >= 6 && mode <= 14) return 2;
        return 0;
    endfunction

    logic can_emit;
    assign can_emit = !m_axis_tvalid || m_axis_tready;

    // Invert the same scan ROM as the quantizer at elaboration. The loader
    // writes directly in scan order and tracks the last significant position.
    // Horizontal and vertical scans only apply to 4x4 / 8x8 in Main 4:2:0.
    typedef logic [63:0][5:0] inverse_rom_t;
    function automatic inverse_rom_t diagonal(input integer size_log);
        inverse_rom_t table_data;
        table_data = '0;
        for (integer i = 0; i < (1 << (size_log * 2)); i++)
            table_data[scan_xy(size_log, 0, i)] = i[5:0];
        return table_data;
    endfunction

    localparam inverse_rom_t DIAG4 = diagonal(2), DIAG8 = diagonal(3);
    logic [4:0] x_in, y_in, limit;
    logic [1:0] load_scan;
    logic [5:0] outer_pos, group_in;
    logic [3:0] inner_pos;
    logic [63:0] header;
    logic [5:0] outer_xy, inner_xy;
    assign outer_xy = {y_in[4:2], x_in[4:2]};
    assign inner_xy = {1'b0, y_in[1:0], 1'b0, x_in[1:0]};

    always_comb begin
        case (load_scan)
            1: inner_pos = {y_in[1:0], x_in[1:0]};
            2: inner_pos = {x_in[1:0], y_in[1:0]};
            default: inner_pos = DIAG4[inner_xy][3:0];
        endcase
        case (header[2:0])
            2: begin
                group_in = 0;
                outer_pos = 0;
            end
            3: begin
                group_in = {4'b0, y_in[2], x_in[2]};
                outer_pos = load_scan == 1 ? group_in : {4'b0, x_in[2], y_in[2]};
            end
            4: begin
                group_in = {2'b0, y_in[3:2], x_in[3:2]};
                outer_pos = DIAG4[outer_xy];
            end
            default: begin
                group_in = outer_xy;
                outer_pos = DIAG8[outer_xy];
            end
        endcase
    end

    // Two banks allow the next TB to load while its predecessor is encoded.
    // A FIFO keeps intervening syntax in order. Reserve a FIFO entry and a
    // bank at the header, commit only after the final level reaches memory.
    typedef enum logic [1:0] {TOKEN, LOAD, DRAIN, COMMIT} load_state_t;
    load_state_t load_state;
    typedef struct packed {
        logic [63:0] token;
        logic [63:0] significant;
        logic [9:0] last;
    } descriptor_t;
    descriptor_t fifo [0:15];
    logic [3:0] write_ptr, read_ptr;
    logic [4:0] count;
    logic [1:0] banks_used;
    logic write_bank, read_bank;
    logic [63:0] load_sig;
    logic [9:0] load_pos, load_last;
    logic [5:0] write_group;
    logic [9:0] write_pos;
    logic [25:0] write_data;
    logic write_level;
    logic [3:0] kind;
    logic [2:0] size_log;
    logic [5:0] direction;
    assign kind = s_axis_tdata[63:60];
    assign size_log = s_axis_tdata[2:0];
    assign direction = s_axis_tdata[9:4];
    assign s_axis_tready = rst_n && (load_state == LOAD ||
        (load_state == TOKEN && count < 16 && (kind != CMD_TB || banks_used < 2)));
    logic accept, reserve, retire, push, pop;
    assign accept = s_axis_tvalid && s_axis_tready;
    assign reserve = accept && load_state == TOKEN && kind == CMD_TB;
    assign retire = can_emit && state == NEXT_GROUP && group_index == 0;
    assign push = (accept && load_state == TOKEN && kind != CMD_TB) || load_state == COMMIT;
    assign pop = can_emit && state == IDLE && count != 0;

    descriptor_t head;
    assign head = fifo[read_ptr];

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            protocol_error <= 0;
            load_state <= TOKEN;
            write_level <= 0;
            write_bank <= 0;
            read_bank <= 0;
            banks_used <= 0;
            write_ptr <= 0;
            read_ptr <= 0;
            count <= 0;
        end else begin
            case ({push, pop})
                2'b10: count <= count + 1'b1;
                2'b01: count <= count - 1'b1;
                default: ;
            endcase
            case ({reserve, retire})
                2'b10: banks_used <= banks_used + 1'b1;
                2'b01: banks_used <= banks_used - 1'b1;
                default: ;
            endcase
            if (retire) read_bank <= !read_bank;
            if (pop) read_ptr <= read_ptr + 1'b1;
            if (push) begin
                fifo[write_ptr] <= {load_state == COMMIT ? header : s_axis_tdata, load_sig, load_last};
                write_ptr <= write_ptr + 1'b1;
            end
            write_level <= accept && load_state == LOAD;
            if (write_level && write_data[15:0] != 0) begin
                load_sig[write_group] <= 1;
                if (write_pos > load_last) load_last <= write_pos;
            end
            case (load_state)
                TOKEN: if (accept) begin
                    if (kind == CMD_LEVEL) protocol_error <= 1;
                    if (kind == CMD_TB) begin
                        if (size_log < 2 || size_log > 5 || direction > 34 ||
                            (s_axis_tdata[11] && !s_axis_tdata[10])) protocol_error <= 1;
                        header <= s_axis_tdata;
                        load_scan <= 2'(scan_for_mode(size_log, s_axis_tdata[3], direction));
                        limit <= (5'd1 << size_log) - 1'b1;
                        x_in <= 0;
                        y_in <= 0;
                        load_sig <= 0;
                        load_last <= 0;
                        load_pos <= 0;
                        load_state <= LOAD;
                    end
                end
                LOAD: if (accept) begin
                    if (kind != CMD_LEVEL) protocol_error <= 1;
                    write_group <= group_in;
                    write_pos <= {outer_pos, inner_pos};
                    write_data <= {load_pos, s_axis_tdata[15:0]};
                    load_pos <= load_pos + 1'b1;
                    if (x_in == limit) begin
                        x_in <= 0;
                        y_in <= y_in + 1'b1;
                        if (y_in == limit) load_state <= DRAIN;
                    end else x_in <= x_in + 1'b1;
                end
                DRAIN: load_state <= COMMIT;
                COMMIT: begin
                    // An all-zero block must be represented by CBF=0 only.
                    if (load_sig == 0) protocol_error <= 1;
                    write_bank <= !write_bank;
                    load_state <= TOKEN;
                end
            endcase
        end
    end

    // Simple dual-port RAM, one-cycle read. Hold both the original raster
    // index and level on a stall, including when skipping an empty group.
    logic [25:0] block_ram [0:2047];
    logic [9:0] raster;
    logic signed [15:0] level;
    logic fetch;
    logic [9:0] next_scan;
    always_comb begin
        case (state)
            PRIME: next_scan = scan_pos[9:0];
            NEXT_GROUP: next_scan = {group_index[5:0], 4'b0} - 10'd1;
            default: next_scan = scan_pos[9:0] - 10'd1;
        endcase
    end
    assign fetch = state == PRIME || (state == NEXT_GROUP && group_index != 0) ||
                 (state == SIG && scan_pos[3:0] != 0);
    always_ff @(posedge clk) begin
        if (write_level) block_ram[{write_bank, write_pos}] <= write_data;
        if (can_emit && fetch) {raster, level} <= block_ram[{read_bank, next_scan}];
    end
    logic [15:0] magnitude, current_abs, base_level;
    assign magnitude = level < 0 ? -level : level;
    assign current_abs = magnitudes[idx[3:0]];
    assign base_level = idx < 8 ? (first_two ? 16'd3 : 16'd2) : 16'd1;

    // Vertical scans exchange X and Y before sending the last position.
    integer raster_x, raster_y, prefix_ctx, last_group, max_group;
    integer suffix_coord, suffix_length, neighbour_pattern, group_ctx;
    logic suppress_sign;
    always_comb begin
        raster_x = int'(raster) & ((1 << log2_n) - 1);
        raster_y = int'(raster) >> log2_n;
        prefix_ctx = last_prefix_context(log2_n, channel, prefix);
        last_group = last_group_idx(state == LAST_X ? coord_x : coord_y);
        max_group = last_group_idx((1 << log2_n) - 1);
        suffix_coord = state == SUFFIX_X ? coord_x : coord_y;
        suffix_length = last_suffix_length(last_group_idx(suffix_coord));
    end
    assign neighbour_pattern = group_pattern(group_id, groups, log2_n, sig_group);
    assign group_ctx = channel * 2 + int'(neighbour_pattern != 0);
    assign suppress_sign = hide && last_nz - first_nz >= 4;

    always_ff @(posedge clk) begin : encode
        if (!rst_n) begin
            state <= IDLE;
            m_axis_tvalid <= 0;
            m_axis_tdata <= 0;
            scan_pos <= 0;
            log2_n <= 2;
            scan_kind <= 0;
            idx <= 0;
        end else if (can_emit) begin
            m_axis_tvalid <= 0;
            case (state)
                IDLE: if (pop) begin
                    if (head.token[63:60] == CMD_TB) begin
                        log2_n <= int'(head.token[2:0]);
                        groups <= 1 << (head.token[2:0] - 2);
                        channel <= int'(head.token[3]);
                        scan_kind <= scan_for_mode(head.token[2:0], head.token[3], head.token[9:4]);
                        hide <= head.token[12];
                        sig_group <= head.significant;
                        scan_pos <= int'(head.last);
                        last_pos <= int'(head.last);
                        group_index <= int'(head.last[9:4]);
                        prefix <= 0;
                        c1 <= 1;
                        if (head.token[10]) begin
                            m_axis_tvalid <= 1;
                            m_axis_tdata <= flag(CTX_SKIP, int'(head.token[3]), head.token[11]);
                        end
                        state <= PRIME;
                    end else begin
                        m_axis_tdata <= head.token;
                        m_axis_tvalid <= 1;
                    end
                end
                PRIME: state <= COORDS;
                COORDS: begin
                    coord_x <= scan_kind == 2 ? raster_y : raster_x;
                    coord_y <= scan_kind == 2 ? raster_x : raster_y;
                    state <= LAST_X;
                end
                LAST_X, LAST_Y: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= flag(state == LAST_X ? CTX_LAST_X : CTX_LAST_Y,
                                         prefix_ctx, prefix < last_group);
                    if (prefix == last_group || prefix + 1 == max_group) begin
                        prefix <= 0;
                        state <= state == LAST_X ? LAST_Y : SUFFIX_X;
                    end else prefix <= prefix + 1;
                end
                SUFFIX_X, SUFFIX_Y: begin
                    if (suffix_length != 0) begin
                        // g_uiMinInGroup is a multiple of 2^suffix_length.
                        m_axis_tvalid <= 1;
                        m_axis_tdata <= bits_ep(suffix_length, suffix_coord);
                    end
                    state <= state == SUFFIX_X ? SUFFIX_Y : GROUP_ADDR;
                end
                GROUP_ADDR: begin
                    group_id <= group_of(int'(raster));
                    state <= GROUP;
                end
                GROUP: begin
                    pattern <= neighbour_pattern;
                    nz <= 0;
                    signs <= 0;
                    if (group_index != 0 && group_index != (last_pos >> 4)) begin
                        m_axis_tvalid <= 1;
                        m_axis_tdata <= flag(CTX_SIG_GROUP, group_ctx, sig_group[group_id]);
                        state <= sig_group[group_id] ? SIG : NEXT_GROUP;
                    end else state <= SIG;
                end
                SIG: begin
                    // The last coefficient is known. A nonempty group can
                    // also imply its DC coefficient after 15 zeros.
                    if (scan_pos != last_pos && (scan_pos[3:0] != 0 || group_index == 0 || nz != 0)) begin
                        m_axis_tvalid <= 1;
                        m_axis_tdata <= flag(CTX_SIG_COEFF, sig_context(int'(raster), pattern), level != 0);
                    end
                    if (level != 0) begin
                        magnitudes[nz[3:0]] <= magnitude;
                        signs <= {signs[14:0], level[15]};
                        if (nz == 0) last_nz <= scan_pos;
                        first_nz <= scan_pos;
                        nz <= nz + 1;
                    end
                    if (scan_pos[3:0] == 0) state <= LEVEL_BEGIN;
                    else scan_pos <= scan_pos - 1;
                end
                LEVEL_BEGIN: begin
                    if (nz == 0) state <= NEXT_GROUP;
                    else begin
                        ctx_set <= context_set(group_index, int'(c1 == 0));
                        c1 <= 1;
                        first_c2 <= -1;
                        idx <= 0;
                        state <= ONE;
                    end
                end
                ONE: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= flag(CTX_GREATER_ONE, ctx_set * 4 + c1, current_abs > 1);
                    if (current_abs > 1) begin
                        c1 <= 0;
                        if (first_c2 < 0) first_c2 <= idx;
                    end else if (c1 > 0 && c1 < 3) c1 <= c1 + 1;
                    if (idx == 7 || idx == nz - 1) state <= TWO;
                    else idx <= idx + 1;
                end
                TWO: begin
                    if (first_c2 >= 0) begin
                        m_axis_tvalid <= 1;
                        m_axis_tdata <= flag(CTX_GREATER_TWO, ctx_set, magnitudes[first_c2[3:0]] > 2);
                    end
                    state <= SIGNS;
                end
                SIGNS: begin
                    m_axis_tvalid <= 1;
                    m_axis_tdata <= bits_ep(nz - int'(suppress_sign), int'(signs) >> suppress_sign);
                    rice <= 0;
                    first_two <= 1;
                    idx <= 0;
                    state <= REMAIN;
                end
                REMAIN: begin
                    if (current_abs >= base_level) begin
                        m_axis_tvalid <= 1;
                        m_axis_tdata <= {4'd4, 25'd0, rice[2:0], 16'd0, current_abs - base_level};
                        if (int'(current_abs) > (3 << rice) && rice < 4) rice <= rice + 1;
                    end
                    if (current_abs >= 2) first_two <= 0;
                    if (idx == nz - 1) state <= NEXT_GROUP;
                    else idx <= idx + 1;
                end
                NEXT_GROUP: begin
                    if (group_index == 0) state <= IDLE;
                    else begin
                        scan_pos <= group_index * 16 - 1;
                        group_index <= group_index - 1;
                        state <= GROUP_ADDR;
                    end
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
