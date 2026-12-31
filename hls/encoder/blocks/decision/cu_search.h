#pragma once
#include <stdint.h>

// One YUV420 CTU, four pixels per word. Banks 0..3 hold the 2Nx2N
// alternatives by depth. Bank 4 holds the optional NxN trials at depth 3.
namespace cu {
constexpr unsigned Words=1536, Nodes=85, Banks=5;
enum Input { EdgeStop=1, ZeroStop=2, FullValid=4, QuadValid=8 };
enum Decision { Visited=1, Split=2, Quad=4, Aborted=8 };
enum Status { Invalid=0, Accepted=1, RepairRequired=2 };

inline unsigned offset(unsigned c,unsigned x,unsigned y) {
    return c==0 ? y*16+x/4 : 1024+(c-1)*256+y*8+x/4;
}
inline unsigned slot(unsigned x,unsigned y,unsigned d) {
    return ((1u<<(2*d))-1)/3 + ((y>>(6-d))<<d) + (x>>(6-d));
}
}

int cu_search(unsigned width,unsigned height,int qp,unsigned estimated_bins,unsigned bin_limit,
              const uint32_t orig[1536],const uint32_t recon[7680],
              const uint64_t rates[85],const uint64_t syntax[85],const uint8_t flags[85],
              uint8_t tree[85],uint32_t raster[1536],uint64_t& bits,uint64_t& distortion);
