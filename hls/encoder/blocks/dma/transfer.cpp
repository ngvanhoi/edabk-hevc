#include <stdint.h>

// One rectangular component transfer, DDR address programmed over AXI-Lite.
bool transfer(uint8_t* ddr, uint8_t tile[4096], uint32_t capacity, uint32_t stride,
              unsigned w, unsigned h, bool writeBack) {
#pragma HLS INTERFACE m_axi port=ddr offset=slave bundle=mem max_read_burst_length=64 max_write_burst_length=64
#pragma HLS INTERFACE s_axilite port=ddr bundle=ctrl
#pragma HLS INTERFACE s_axilite port=capacity bundle=ctrl
#pragma HLS INTERFACE s_axilite port=stride bundle=ctrl
#pragma HLS INTERFACE s_axilite port=w bundle=ctrl
#pragma HLS INTERFACE s_axilite port=h bundle=ctrl
#pragma HLS INTERFACE s_axilite port=writeBack bundle=ctrl
#pragma HLS INTERFACE s_axilite port=return bundle=ctrl
#pragma HLS INTERFACE ap_memory port=tile
    if (!w || !h || w>64 || h>64 || stride<w || uint64_t(h-1)*stride+w>capacity) return false;
    for (unsigned y=0;y<h;y++) {
        if (writeBack) {
            for (unsigned x=0;x<w;x++) {
#pragma HLS PIPELINE II=1
                ddr[y*stride+x]=tile[64*y+x];
            }
        } else {
            for (unsigned x=0;x<w;x++) {
#pragma HLS PIPELINE II=1
                tile[64*y+x]=ddr[y*stride+x];
            }
        }
    }
    return true;
}
