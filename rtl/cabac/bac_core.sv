// Main 8-bit All-Intra CABAC arithmetic engine. Output is byte-aligned RBSP.
module bac_core (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [15:0] s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    output logic [7:0]  m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        m_axis_tlast,
    output logic        protocol_error
);
    localparam logic [2:0] INIT = 0, CTX = 1, EP = 2, TRM = 3, ALIGN = 4, FINISH = 5;
    localparam logic [7:0] LAST_CONTEXT = 201;
    localparam int FIFO_LOG2 = 4;
    localparam logic [FIFO_LOG2:0] FIFO_DEPTH = 1 << FIFO_LOG2;

    // count includes the first byte and any repeated fill bytes.
    // Only the final run appends one or two bytes from tail.
    typedef struct packed {
        logic [31:0] count;
        logic [7:0] first_byte;
        logic [7:0] fill_byte;
        logic [15:0] tail;
        logic [1:0] tail_count;
    } byte_run_t;

    `include "cabac_tables.svh"

    logic active, initializing;
    logic [7:0] init_ctx;
    logic [5:0] init_qp;
    logic init_write;
    logic [7:0] init_write_ctx;
    logic [6:0] init_write_state;
    logic [6:0] contexts [0:LAST_CONTEXT];
    // With bits_left >= 12, low + range is bounded by 2^21.
    logic [20:0] low, next_low;
    logic [27:0] shifted_low;
    logic [8:0] range_value, next_range, mps_range, lps;
    logic [4:0] bits_left, next_bits, shifted_bits;
    logic [7:0] buffered;
    logic [31:0] buffered_count;
    logic [6:0] model, next_model;
    logic [2:0] renorm_bits;
    logic [38:0] lps_word;
    logic [7:0] init_byte;
    logic signed [12:0] init_slope, init_offset, init_value_unclipped;
    logic [6:0] state_init;
    logic [20:0] finish_low;
    logic [15:0] stop_word;
    logic [4:0] carry_shift, tail_bits;
    logic carry;
    logic event_valid, event_final, event_carry;
    logic [27:0] event_low;
    logic [4:0] event_shift;
    logic [8:0] event_lead;
    logic [15:0] event_tail;
    logic [1:0] event_tail_count;

    byte_run_t fifo [0:FIFO_DEPTH - 1];
    byte_run_t run_in, head_run;
    logic [FIFO_LOG2 - 1:0] write_ptr, read_ptr;
    logic [FIFO_LOG2:0] occupancy;
    logic [32:0] byte_index, run_size;
    logic add_run, remove_run, last_in_run;

    logic [2:0] opcode;
    logic [7:0] ctx_id;
    logic bin_value, in_transfer, out_transfer;
    assign opcode = s_axis_tdata[15:13];
    assign ctx_id = s_axis_tdata[7:0];
    assign bin_value = s_axis_tdata[8];
    assign in_transfer = s_axis_tvalid && s_axis_tready;
    assign out_transfer = m_axis_tvalid && m_axis_tready;

    assign s_axis_tready = rst_n && !initializing &&
        (active ? occupancy < FIFO_DEPTH - 1 : occupancy == 0 && !event_valid);
    assign head_run = fifo[read_ptr];
    assign run_size = {1'b0, head_run.count} + {{31{1'b0}}, head_run.tail_count};
    assign last_in_run = byte_index == run_size - 1'b1;
    assign m_axis_tvalid = occupancy != 0;
    assign m_axis_tlast = m_axis_tvalid && head_run.tail_count != 0 && last_in_run;
    assign remove_run = out_transfer && last_in_run;

    always_comb begin
        if (byte_index < {1'b0, head_run.count})
            m_axis_tdata = byte_index == 0 ? head_run.first_byte : head_run.fill_byte;
        else if (byte_index == {1'b0, head_run.count})
            m_axis_tdata = head_run.tail[15:8];
        else
            m_axis_tdata = head_run.tail[7:0];
    end

    // LUT contents and QP initialization both derive from the reference context model.
    always_comb begin
        init_byte = init_value(init_ctx);
        init_slope = $signed({9'b0, init_byte[7:4]}) * 13'sd5 - 13'sd45;
        init_offset = $signed({6'b0, init_byte[3:0], 3'b0}) - 13'sd16;
        init_value_unclipped = ((init_slope * $signed({7'b0, init_qp})) >>> 4) + init_offset;
        if (init_value_unclipped < 1)
            state_init = 7'd124;
        else if (init_value_unclipped > 126)
            state_init = 7'd125;
        else if (init_value_unclipped >= 64)
            state_init = {init_value_unclipped[5:0], 1'b1};
        else
            state_init = {~init_value_unclipped[5:0], 1'b0};
    end

    // Select the LPS range, then renormalize the interval for this bin.
    always_comb begin
        model = contexts[ctx_id];
        lps_word = lps_entry(model[6:1]);
        case (range_value[7:6])
            0: lps = {1'b0, lps_word[7:0]};
            1: lps = {1'b0, lps_word[15:8]};
            2: lps = {1'b0, lps_word[23:16]};
            default: lps = {1'b0, lps_word[31:24]};
        endcase
        mps_range = range_value - lps;
        if (lps[7]) renorm_bits = 1;
        else if (lps[6]) renorm_bits = 2;
        else if (lps[5]) renorm_bits = 3;
        else if (lps[4]) renorm_bits = 4;
        else if (lps[3]) renorm_bits = 5;
        else renorm_bits = 6; // Includes the unreachable probability state 63.

        shifted_low = {7'b0, low};
        shifted_bits = bits_left;
        next_range = range_value;
        next_model = model;
        case (opcode)
            CTX: begin
                if (bin_value != model[0]) begin
                    shifted_low = ({7'b0, low} + {19'b0, mps_range}) << renorm_bits;
                    shifted_bits = bits_left - {2'b0, renorm_bits};
                    next_range = lps << renorm_bits;
                    next_model = lps_word[38:32] ^ {6'b0, model[0]};
                end else begin
                    if (model[6:1] < 62) next_model = model + 7'd2;
                    next_range = mps_range;
                    if (!mps_range[8]) begin
                        shifted_low = {7'b0, low} << 1;
                        shifted_bits = bits_left - 1'b1;
                        next_range = mps_range << 1;
                    end
                end
            end
            EP: begin
                shifted_low = ({7'b0, low} << 1) + (bin_value ? {19'b0, range_value} : 28'b0);
                shifted_bits = bits_left - 1'b1;
            end
            TRM: begin
                next_range = range_value - 9'd2;
                if (bin_value) begin
                    shifted_low = ({7'b0, low} + {19'b0, next_range}) << 7;
                    shifted_bits = bits_left - 5'd7;
                    next_range = 9'd256;
                end else if (!next_range[8]) begin
                    shifted_low = {7'b0, low} << 1;
                    shifted_bits = bits_left - 1'b1;
                    next_range = next_range << 1;
                end
            end
            ALIGN: next_range = 9'd256;
            default: ;
        endcase

        next_low = shifted_low[20:0];
        next_bits = shifted_bits;
        if (shifted_bits < 12) begin
            next_bits = shifted_bits + 5'd8;
            next_low = shifted_low[20:0] & (21'h1fffff >> (next_bits - 5'd11));
        end
    end

    assign event_lead = 9'(event_low >> event_shift);

    always_comb begin
        carry_shift = 5'd0 - bits_left; // 32 - bits_left, with bits_left always nonzero.
        carry = (low >> carry_shift) != 0;
        finish_low = carry ? low - (21'd1 << carry_shift) : low;
        tail_bits = 5'd24 - bits_left;
        stop_word = {2'b0, finish_low[20:8], 1'b1} << (5'd15 - tail_bits);

        // Resolve carry and any run of outstanding 0xff bytes after the
        // arithmetic feedback has accepted the next bin.
        run_in = '0;
        if (event_final) begin
            run_in.count = event_carry && buffered_count == 0 ? 32'd1 : buffered_count;
            run_in.first_byte = buffered + {7'b0, event_carry};
            run_in.fill_byte = event_carry ? 8'h00 : 8'hff;
            run_in.tail = event_tail;
            run_in.tail_count = event_tail_count;
        end else if (event_lead != 9'h0ff) begin
            run_in.count = buffered_count;
            run_in.first_byte = buffered + {7'b0, event_lead[8]};
            run_in.fill_byte = event_lead[8] ? 8'h00 : 8'hff;
        end
    end

    logic has_init_context, legal_active_cmd;
    assign has_init_context = init_ctx <= LAST_CONTEXT;
    assign legal_active_cmd = opcode >= CTX && opcode <= FINISH &&
        (opcode != CTX || ctx_id <= LAST_CONTEXT);
    assign add_run = event_valid && (run_in.count != 0 || run_in.tail_count != 0);

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            active <= 0;
            initializing <= 0;
            init_ctx <= 0;
            init_qp <= 0;
            init_write <= 0;
            init_write_ctx <= 0;
            init_write_state <= 0;
            low <= 0;
            range_value <= 9'd510;
            bits_left <= 5'd23;
            buffered <= 8'hff;
            buffered_count <= 0;
            event_valid <= 0;
            event_final <= 0;
            event_carry <= 0;
            event_low <= 0;
            event_shift <= 0;
            event_tail <= 0;
            event_tail_count <= 0;
            protocol_error <= 0;
        end else begin
            event_valid <= 0;
            if (event_valid && !event_final) begin
                if (event_lead == 9'h0ff) buffered_count <= buffered_count + 1'b1;
                else begin
                    buffered <= event_lead[7:0];
                    buffered_count <= 32'd1;
                end
            end
            if (initializing) begin
                init_write <= has_init_context;
                if (has_init_context) begin
                    init_write_ctx <= init_ctx;
                    init_write_state <= state_init;
                    init_ctx <= init_ctx + 1'b1;
                end
                if (init_write) contexts[init_write_ctx] <= init_write_state;
                if (init_write && init_write_ctx == LAST_CONTEXT) begin
                    initializing <= 0;
                    active <= 1;
                end
            end else if (in_transfer) begin
                if (!active && opcode == INIT && s_axis_tdata[5:0] <= 51) begin
                    init_ctx <= 0;
                    init_qp <= s_axis_tdata[5:0];
                    initializing <= 1;
                    low <= 0;
                    range_value <= 9'd510;
                    bits_left <= 5'd23;
                    buffered <= 8'hff;
                    buffered_count <= 0;
                end else if (active && legal_active_cmd) begin
                    if (opcode == FINISH) begin
                        active <= 0;
                        event_valid <= 1;
                        event_final <= 1;
                        event_carry <= carry;
                        event_tail <= stop_word;
                        event_tail_count <= tail_bits < 8 ? 2'd1 : 2'd2;
                    end else begin
                        low <= next_low;
                        range_value <= next_range;
                        bits_left <= next_bits;
                        if (shifted_bits < 12) begin
                            event_valid <= 1;
                            event_final <= 0;
                            event_low <= shifted_low;
                            event_shift <= 5'd24 - shifted_bits;
                        end
                        if (opcode == CTX) contexts[ctx_id] <= next_model;
                    end
                end else protocol_error <= 1;
            end
        end
    end

    // Output FIFO drains independently while the arithmetic engine runs.
    always_ff @(posedge clk) begin
        if (!rst_n) begin
            occupancy <= 0;
            write_ptr <= 0;
            read_ptr <= 0;
            byte_index <= 0;
        end else begin
            if (add_run) begin
                fifo[write_ptr] <= run_in;
                write_ptr <= write_ptr + 1'b1;
            end
            if (out_transfer) begin
                if (remove_run) begin
                    read_ptr <= read_ptr + 1'b1;
                    byte_index <= 0;
                end else byte_index <= byte_index + 1'b1;
            end
            case ({add_run, remove_run})
                2'b10: occupancy <= occupancy + 1'b1;
                2'b01: occupancy <= occupancy - 1'b1;
                default: ;
            endcase
        end
    end
endmodule
