    // Shared by integer RDOQ and the Main-profile coefficient binarizer.
    // Both modules declare log2_n, scan_kind and channel.
    `include "coeff_tables.svh"
    function automatic integer coeff_scan(input integer log_size, kind, position);
        integer outer_xy, inner_xy;
        outer_xy = scan_xy(log_size - 2, kind, position >> 4);
        inner_xy = scan_xy(2, kind, position & 15);
        return (((outer_xy >> 3) * 4 + (inner_xy >> 3)) << log_size)
             + (outer_xy & 7) * 4 + (inner_xy & 7);
    endfunction

    function automatic integer context_set(input integer scan_group, greater1);
        return (channel != 0 ? 4 : (scan_group > 0 ? 2 : 0)) + greater1;
    endfunction

    // Pattern bit 0 describes the group on the right, bit 1 the one below.
    // The address can stay unchanged across blocks with different flags.
    // Pass the flags and geometry explicitly so that either change updates the pattern.
    function automatic integer group_pattern(
        input integer address, groups_per_row, log_size,
        input logic [63:0] flags
    );
        integer x, y, right_sig, below_sig;
        x = address & (groups_per_row - 1);
        y = address >> (log_size - 2);
        right_sig = 0;
        below_sig = 0;
        if (x < groups_per_row - 1) right_sig = int'(flags[address + 1]);
        if (y < groups_per_row - 1) below_sig = int'(flags[address + groups_per_row]);
        return right_sig + 2 * below_sig;
    endfunction

    function automatic integer sig_context(input integer raster, pat);
        integer x, y, channel_base, offset, count, diagonal;
        x = raster & ((1 << log2_n) - 1);
        y = raster >> log2_n;
        channel_base = channel != 0 ? 28 : 0;
        if (raster == 0) return channel_base;

        // A 4x4 TU uses a fixed context map. Larger TUs use the
        // neighbouring groups and the position inside this 4x4 group.
        if (log2_n == 2) begin
            case (raster)
                1:      offset = 1;
                4:      offset = 2;
                5:      offset = 3;
                2, 6:   offset = 4;
                3, 7:   offset = 5;
                8, 9:   offset = 6;
                12, 13: offset = 7;
                default: offset = 8;
            endcase
            return channel_base + offset;
        end

        diagonal = (x & 3) + (y & 3);
        case (pat)
            0: count = diagonal >= 3 ? 0 : (diagonal >= 1 ? 1 : 2);
            1: count = (y & 3) >= 2 ? 0 : ((y & 3) >= 1 ? 1 : 2);
            2: count = (x & 3) >= 2 ? 0 : ((x & 3) >= 1 ? 1 : 2);
            default: count = 2;
        endcase
        offset = log2_n == 3 ? 9 : (channel != 0 ? 12 : 21);
        if (log2_n == 3 && channel == 0 && scan_kind != 0) offset += 6;
        if (channel == 0 && ((x >> 2) + (y >> 2)) > 0) offset += 3;
        return channel_base + offset + count;
    endfunction

    // RDOQ estimates and CABAC encodes last_sig_coeff_x/y using the same
    // context offset within the X or Y table.
    function automatic integer last_prefix_context(input integer log_size, is_chroma, prefix_idx);
        integer size_idx, offset, shift;
        size_idx = log_size - 2;
        if (is_chroma != 0) begin
            offset = 15;
            shift = size_idx;
        end else begin
            offset = size_idx * 3 + ((size_idx + 1) >> 2);
            shift = (size_idx + 3) >> 2;
        end
        return offset + (prefix_idx >> shift);
    endfunction

    function automatic integer last_suffix_length(input integer group_idx);
        return group_idx > 3 ? (group_idx - 2) >> 1 : 0;
    endfunction

    function automatic integer last_group_idx(input integer coord);
        if (coord < 4) return coord;
        if (coord < 6) return 4;
        if (coord < 8) return 5;
        if (coord < 12) return 6;
        if (coord < 16) return 7;
        if (coord < 24) return 8;
        return 9;
    endfunction
