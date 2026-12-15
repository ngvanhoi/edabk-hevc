// Expand primitive context, fixed-length and truncated unary commands.
module cabac_bins (
    input  logic        clk,
    input  logic        rst_n,
    input  logic [63:0] s_axis_tdata,
    input  logic        s_axis_tvalid,
    output logic        s_axis_tready,
    output logic [7:0]  m_axis_tdata,
    output logic        m_axis_tvalid,
    input  logic        m_axis_tready,
    output logic        m_axis_tlast,
    output logic        protocol_error
);
    `include "cabac_groups.svh"

    localparam logic [3:0] RAW = 0, EP_BITS = 1, CTX_GROUP = 2, EP_TRUNC_UNARY = 3;
    logic [31:0] bits_pending;
    logic [5:0] remaining, length, unary_value, unary_max;
    logic local_error, core_error, legal, is_packet, pending_packet;
    logic [15:0] single_command, core_command;
    logic [5:0] group_size;
    logic [7:0] group_base;
    logic [7:0] context_index;
    logic core_ready, core_valid, can_refill;

    logic [3:0] kind;
    assign kind = s_axis_tdata[63:60];
    assign {group_size, group_base} = ctx_group(s_axis_tdata[13:9]);
    assign context_index = group_base + {2'b0, s_axis_tdata[5:0]};
    assign unary_value = s_axis_tdata[5:0];
    assign unary_max = s_axis_tdata[37:32];

    // Truncated unary omits the terminating zero at the maximum.
    assign length = kind == EP_TRUNC_UNARY ? unary_value + {5'b0, unary_value != unary_max} :
                    s_axis_tdata[37:32];
    assign is_packet = kind == EP_BITS || kind == EP_TRUNC_UNARY;

    always_comb begin
        case (kind)
            RAW: legal = 1;
            CTX_GROUP: legal = s_axis_tdata[5:0] < group_size;
            EP_BITS: legal = length <= 32;
            EP_TRUNC_UNARY: legal = unary_value <= unary_max && unary_max <= 32;
            default: legal = 0;
        endcase
    end

    assign can_refill = !core_valid || core_ready;

    // Keep the next primitive in a single elastic slot. Refill it on
    // the same edge that transfers the final bin of the current primitive.
    assign s_axis_tready = rst_n && (remaining == 0 || (remaining == 1 && can_refill));
    assign protocol_error = local_error || core_error;

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            bits_pending <= 0;
            remaining <= 0;
            local_error <= 0;
            pending_packet <= 0;
            single_command <= 0;
            core_command <= 0;
            core_valid <= 0;
        end else begin
            if (can_refill) begin
                core_command <= pending_packet ? {3'd2, 4'b0, bits_pending[31], 8'b0} : single_command;
                core_valid <= remaining != 0;
            end
            if (s_axis_tvalid && s_axis_tready) begin
                if (!legal) begin
                    local_error <= 1;
                    remaining <= 0;
                end else remaining <= is_packet ? length : 6'd1;
                pending_packet <= is_packet;
                single_command <= kind == CTX_GROUP ?
                    {3'd1, 4'b0, s_axis_tdata[8], context_index} : s_axis_tdata[15:0];
                bits_pending <= kind == EP_BITS ? s_axis_tdata[31:0] << (6'd32 - length) :
                                ~(32'hffffffff >> unary_value);
            end else if (remaining != 0 && can_refill) begin
                bits_pending <= bits_pending << 1;
                remaining <= remaining - 1'b1;
            end
        end
    end

    bac_core core (
        .clk, .rst_n,
        .s_axis_tdata(core_command), .s_axis_tvalid(core_valid), .s_axis_tready(core_ready),
        .m_axis_tdata, .m_axis_tvalid, .m_axis_tready, .m_axis_tlast, .protocol_error(core_error)
    );
endmodule
