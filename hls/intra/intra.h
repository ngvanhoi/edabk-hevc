#pragma once
#include <ap_axi_sdata.h>
#include <hls_stream.h>

using Residual = ap_axis<16,0,0,0>;
using Pixel = unsigned char;

bool hevc_intra(Pixel log2_size, Pixel mode, bool luma, bool smoothing, bool strong,
                const Pixel above[65], const Pixel left[65], const Pixel original[1024],
                Pixel prediction[1024], hls::stream<Residual>& residual);
