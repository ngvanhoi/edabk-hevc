// Main 8-bit, square TU. LANES outputs x LANES terms, two rounded passes.
module hevc_transform #(
    parameter bit WIDE = 0
) (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               cfg_valid,
    output logic               cfg_ready,
    input  logic        [2:0]  cfg_log2_size,
    input  logic               cfg_inverse,
    input  logic               cfg_dst,
    input  logic               cfg_skip,
    input  logic               cfg_rotate,
    input  logic signed [15:0] s_axis_tdata,
    input  logic               s_axis_tvalid,
    output logic               s_axis_tready,
    input  logic               s_axis_tlast,
    output logic signed [15:0] m_axis_tdata,
    output logic               m_axis_tvalid,
    input  logic               m_axis_tready,
    output logic               m_axis_tlast,
    output logic               protocol_error
);
    localparam int B = WIDE ? 3 : 2;
    localparam int LANES = 1 << B;
    localparam int AW = 10 - B;
    localparam int GROUPS = 32 / LANES;
    localparam int ROM_BITS = 8 * 4 * GROUPS * GROUPS;
    typedef enum logic [2:0] { CONFIG, LOAD, ISSUE, DRAIN, READ_RESULT, SEND } state_t;
    state_t state;
    logic [2:0] log2_size;
    logic inverse, dst, skip, rotate, second_pass;
    logic [4:0] size_mask, line, frequency, term;
    logic [9:0] last_address, index;
    logic nonzero;
    logic [AW-1:0] destinations [0:5];
    logic [3:0] valid_pipe, first_pipe;
    logic [5:0] last_pipe;
    logic [B-1:0] result_bank, read_row;
    logic [4:0] shift;
    logic signed [31:0] skip_result;
    logic signed [15:0] selected;
    logic signed [15:0] io_read [0:LANES-1], pass_read [0:LANES-1];
    logic signed [15:0] samples [0:LANES-1], stored [0:LANES-1];
    logic signed [7:0] weights [0:LANES-1][0:LANES-1];

    // T32 contains the coefficients of the smaller DCT-II matrices in rows
    // spaced by 32/N. Folding the phase yields 32 magnitudes for all four sizes.
    function automatic logic signed [7:0] dct_weight(input logic [4:0] k, n);
        logic [6:0] phase, folded;
        logic [5:0] angle;
        logic signed [7:0] magnitude;
        phase = 7'(k * {n, 1'b1});
        folded = phase[6] ? 7'd0 - phase : phase;
        angle = folded > 7'd32 ? 6'd0 - folded[5:0] : folded[5:0];
        case (angle)
             0, 16: magnitude = 64;
             1, 2, 3: magnitude = 90;
             4: magnitude = 89;
             5: magnitude = 88;
             6: magnitude = 87;
             7: magnitude = 85;
             8: magnitude = 83;
             9: magnitude = 82;
            10: magnitude = 80;
            11: magnitude = 78;
            12: magnitude = 75;
            13: magnitude = 73;
            14: magnitude = 70;
            15: magnitude = 67;
            17: magnitude = 61;
            18: magnitude = 57;
            19: magnitude = 54;
            20: magnitude = 50;
            21: magnitude = 46;
            22: magnitude = 43;
            23: magnitude = 38;
            24: magnitude = 36;
            25: magnitude = 31;
            26: magnitude = 25;
            27: magnitude = 22;
            28: magnitude = 18;
            29: magnitude = 13;
            30: magnitude = 9;
            31: magnitude = 4;
            default: magnitude = 0;
        endcase
        return folded > 7'd32 ? -magnitude : magnitude;
    endfunction

    function automatic logic signed [7:0] dst_weight(input logic [1:0] k, n);
        case ({k, n})
            0: return 8'sd29;
            1, 11, 12: return 8'sd55;
            2, 4, 5, 14: return 8'sd74;
            3, 8: return 8'sd84;
            7, 10: return -8'sd74;
            9, 15: return -8'sd29;
            13: return -8'sd84;
            default: return 8'sd0;
        endcase
    endfunction

    // Each lane pair needs one constant per submatrix. Generate the
    // ROM at elaboration so there is no cosine phase arithmetic on the clock.
    function automatic logic [ROM_BITS-1:0] weight_rom(input int row, col);
        logic [ROM_BITS-1:0] rom;
        int blocks, address;
        rom = '0;
        for (int size_log = 2; size_log <= 5; size_log++) begin
            blocks = ((1 << size_log) + LANES - 1) / LANES;
            for (int k = 0; k < blocks; k++) begin
                for (int n = 0; n < blocks; n++) begin
                    address = ((size_log - 2) * GROUPS + k) * GROUPS + n;
                    if (row < (1 << size_log) && col < (1 << size_log))
                        rom[8 * address +: 8] = dct_weight(5'((k * LANES + row) << (5 - size_log)),
                                                           5'(n * LANES + col));
                end
            end
        end
        return rom;
    endfunction

    // Map a serial raster position to {row,col}, using a fixed RAM stride
    // of 32 even for smaller blocks. The inverse path starts with columns.
    function automatic logic [9:0] coordinates(input logic [9:0] address);
        logic [4:0] row, col;
        row = 5'(address >> log2_size);
        col = address[4:0] & size_mask;
        return inverse && !skip ? {col, row} : {row, col};
    endfunction

    function automatic logic signed [15:0] clip16(input logic signed [31:0] value);
        if (value > 32767) return 16'sh7fff;
        if (value < -32768) return 16'sh8000;
        return value[15:0];
    endfunction

    assign cfg_ready = rst_n && state == CONFIG;
    assign s_axis_tready = state == LOAD;
    assign m_axis_tvalid = state == SEND;
    assign m_axis_tlast = m_axis_tvalid && index == last_address;

    logic [AW-1:0] store;
    logic last_term, last_frequency, last_write;
    assign store = destinations[5];

    assign last_term = term[4:B] == size_mask[4:B];
    assign last_frequency = frequency[4:B] == size_mask[4:B];
    assign last_write = last_pipe[5] && store == {size_mask[4:B], size_mask};

    logic [9:0] load_xy;
    logic [B-1:0] load_bank;
    assign load_xy = coordinates(skip && rotate ? index ^ last_address : index);
    assign load_bank = load_xy[5+:B] ^ load_xy[B-1:0];

    // Prefetch the next sample only on a transfer. Under backpressure the
    // bank outputs and result_bank stay unchanged, including on TLAST.
    logic fetch;
    logic [9:0] fetch_index, fetch_xy;
    logic [AW-1:0] read_address;
    logic [2*(5-B)+1:0] matrix_block;
    logic [1:0] size_index;
    assign fetch = state == READ_RESULT || (state == SEND && m_axis_tready && !m_axis_tlast);
    assign fetch_index = state == SEND ? index + 1'b1 : index;
    assign fetch_xy = coordinates(fetch_index);
    assign read_address = state == ISSUE ? {line, term[4:B]} : fetch_xy[9:B];
    assign size_index = log2_size[1:0] - 2'd2;
    assign matrix_block = inverse ? {size_index, term[4:B], frequency[4:B]} :
                                    {size_index, frequency[4:B], term[4:B]};

    // Forward shifts depend on N. The inverse shifts are fixed for 8-bit video.
    always_comb begin
        if (inverse) shift = second_pass ? 5'd12 : 5'd7;
        else if (second_pass) shift = 5'd6 + {2'b0, log2_size};
        else shift = {2'b0, log2_size} - 5'd1;
    end

    always_comb begin
        selected = io_read[result_bank];
        if (inverse)
            skip_result = (32'($signed(selected)) + (32'sd1 <<< (3'd6 - log2_size))) >>> (3'd7 - log2_size);
        else
            skip_result = 32'($signed(selected)) <<< (3'd7 - log2_size);
        m_axis_tdata = skip ? skip_result[15:0] : selected;
    end

    // Pass 1 reads io_ram and writes pass_ram. Pass 2 reads pass_ram
    // and writes the final result back to io_ram.
    // XOR banking supports both row reads and transposed column writes.
    // For 4x4 on eight banks, ignore the four uninitialized upper samples.
    for (genvar lane = 0; lane < LANES; lane++) begin : banks
        logic signed [15:0] io_ram [0:(1<<AW)-1], pass_ram [0:(1<<AW)-1];
        logic [B-1:0] read_bank, output_lane;
        logic [AW-1:0] store_address;
        assign read_bank = read_row ^ B'(lane);
        assign output_lane = store[B-1:0] ^ B'(lane);
        assign store_address = {store[AW-1:5], output_lane, store[4:B]};
        always_ff @(posedge clk) begin
            if ((state == ISSUE && !second_pass) || fetch)
                io_read[lane] <= io_ram[read_address];
            if (state == ISSUE && second_pass)
                pass_read[lane] <= pass_ram[read_address];
            if (state == LOAD && s_axis_tvalid && load_bank == B'(lane))
                io_ram[load_xy[9:B]] <= s_axis_tdata;
            else if (last_pipe[5] && second_pass)
                io_ram[store_address] <= stored[output_lane];
            if (last_pipe[5] && !second_pass)
                pass_ram[store_address] <= stored[output_lane];
            if (valid_pipe[0])
                samples[lane] <= lane >= 4 && log2_size == 2 ? 16'sd0 :
                                 second_pass ? pass_read[read_bank] : io_read[read_bank];
        end
    end

    // All output frequencies share the same input samples. Both
    // transforms use one physical matrix, transposed for the inverse path.
    for (genvar out_idx = 0; out_idx < LANES; out_idx++) begin : outputs
        logic signed [23:0] products [0:LANES-1];
        logic signed [31:0] partial, sum, term_sum, rounded;
        for (genvar tap = 0; tap < LANES; tap++) begin : terms
            localparam logic [ROM_BITS-1:0] DCT = weight_rom(out_idx, tap);
            logic signed [7:0] weight;
            always_ff @(posedge clk) begin
                if (state == ISSUE)
                    weights[out_idx][tap] <= dst ? dst_weight(2'(out_idx), 2'(tap)) :
                                                  DCT[{matrix_block, 3'b0} +: 8];
                if (valid_pipe[0])
                    weight <= inverse ? weights[tap][out_idx] : weights[out_idx][tap];
                if (valid_pipe[1])
                    products[tap] <= samples[tap] * weight;
            end
        end
        always_comb begin
            term_sum = 0;
            for (int i = 0; i < LANES; i++)
                term_sum += {{8{products[i][23]}}, products[i]};
            rounded = (sum + (32'sd1 <<< (shift - 1'b1))) >>> shift;
        end
        always_ff @(posedge clk) begin
            if (valid_pipe[2]) partial <= term_sum;
            if (valid_pipe[3]) sum <= first_pipe[3] ? partial : sum + partial;
            if (last_pipe[4]) stored[out_idx] <= clip16(rounded);
        end
    end

    // Keep the transposed destination aligned through RAM/ROM, bank
    // permutation, multiply, reduction, accumulation and rounding. Drain
    // before swapping the source and destination banks between passes.
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            valid_pipe <= 0;
            first_pipe <= 0;
            last_pipe <= 0;
        end else begin
            valid_pipe <= {valid_pipe[2:0], state == ISSUE};
            first_pipe <= {first_pipe[2:0], term == 0};
            last_pipe <= {last_pipe[4:0], state == ISSUE && last_term};
            destinations[0] <= {frequency[4:B], line};
            for (int stage = 1; stage < 6; stage++)
                destinations[stage] <= destinations[stage - 1];
            read_row <= line[B-1:0];
            if (fetch) result_bank <= fetch_xy[5+:B] ^ fetch_xy[B-1:0];
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= CONFIG;
            protocol_error <= 0;
            log2_size <= 2;
            inverse <= 0;
            dst <= 0;
            skip <= 0;
            rotate <= 0;
            second_pass <= 0;
            size_mask <= 0;
            last_address <= 0;
            index <= 0;
            line <= 0;
            frequency <= 0;
            term <= 0;
        end else begin
            case (state)
                CONFIG: if (cfg_valid) begin
                    if (cfg_log2_size < 2 || cfg_log2_size > 5 ||
                        (cfg_dst && (cfg_log2_size != 2 || cfg_skip)) || (cfg_rotate && !cfg_skip)) begin
                        protocol_error <= 1;
                    end else begin
                        state <= LOAD;
                        nonzero <= 0;
                        log2_size <= cfg_log2_size;
                        inverse <= cfg_inverse;
                        dst <= cfg_dst;
                        skip <= cfg_skip;
                        rotate <= cfg_rotate;
                        size_mask <= (5'd1 << cfg_log2_size) - 1'b1;
                        // N*N - 1, with the shift count equal to 2*log2(N).
                        last_address <= (10'd1 << {cfg_log2_size, 1'b0}) - 1'b1;
                        index <= 0;
                        second_pass <= 0;
                        line <= 0;
                        frequency <= 0;
                        term <= 0;
                    end
                end
                LOAD: if (s_axis_tvalid) begin
                    nonzero <= nonzero || s_axis_tdata != 0;
                    if (s_axis_tlast != (index == last_address)) begin
                        protocol_error <= 1;
                        state <= CONFIG;
                    end else if (s_axis_tlast) begin
                        index <= 0;
                        // A zero input stays zero in both directions. Include
                        // this final accepted sample in the bypass decision.
                        state <= skip || (!nonzero && s_axis_tdata == 0) ? READ_RESULT : ISSUE;
                    end else index <= index + 1'b1;
                end
                ISSUE: if (last_term) begin
                    term <= 0;
                    if (last_frequency) begin
                        frequency <= 0;
                        if (line == size_mask) begin
                            line <= 0;
                            state <= DRAIN;
                        end else line <= line + 1'b1;
                    end else frequency <= frequency + 5'(LANES);
                end else term <= term + 5'(LANES);
                DRAIN: if (last_write) begin
                    if (second_pass) state <= READ_RESULT;
                    else begin
                        second_pass <= 1;
                        state <= ISSUE;
                    end
                end
                READ_RESULT: state <= SEND;
                SEND: if (m_axis_tready) begin
                    if (m_axis_tlast) state <= CONFIG;
                    else index <= index + 1'b1;
                end
                default: state <= CONFIG;
            endcase
        end
    end
endmodule
