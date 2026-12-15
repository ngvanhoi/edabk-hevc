// Generated from gen1-golden-model by sim/golden/cabac_tables.py.
function automatic logic [13:0] ctx_group(input logic [4:0] group_id);
    case (group_id)
        5'd0: ctx_group = {6'd3, 8'd0};
        5'd1: ctx_group = {6'd3, 8'd3};
        5'd2: ctx_group = {6'd1, 8'd6};
        5'd3: ctx_group = {6'd1, 8'd7};
        5'd4: ctx_group = {6'd4, 8'd8};
        5'd5: ctx_group = {6'd1, 8'd12};
        5'd6: ctx_group = {6'd1, 8'd13};
        5'd7: ctx_group = {6'd2, 8'd14};
        5'd8: ctx_group = {6'd3, 8'd16};
        5'd9: ctx_group = {6'd5, 8'd19};
        5'd10: ctx_group = {6'd2, 8'd24};
        5'd11: ctx_group = {6'd2, 8'd26};
        5'd12: ctx_group = {6'd10, 8'd28};
        5'd13: ctx_group = {6'd3, 8'd38};
        5'd14: ctx_group = {6'd1, 8'd41};
        5'd15: ctx_group = {6'd4, 8'd42};
        5'd16: ctx_group = {6'd44, 8'd46};
        5'd17: ctx_group = {6'd30, 8'd90};
        5'd18: ctx_group = {6'd30, 8'd120};
        5'd19: ctx_group = {6'd24, 8'd150};
        5'd20: ctx_group = {6'd6, 8'd174};
        5'd21: ctx_group = {6'd1, 8'd180};
        5'd22: ctx_group = {6'd1, 8'd181};
        5'd23: ctx_group = {6'd1, 8'd182};
        5'd24: ctx_group = {6'd2, 8'd183};
        5'd25: ctx_group = {6'd1, 8'd185};
        5'd26: ctx_group = {6'd2, 8'd186};
        5'd27: ctx_group = {6'd2, 8'd188};
        5'd28: ctx_group = {6'd10, 8'd190};
        5'd29: ctx_group = {6'd1, 8'd200};
        5'd30: ctx_group = {6'd1, 8'd201};
        default: ctx_group = '0;
    endcase
endfunction
