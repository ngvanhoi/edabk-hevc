#include "CommonLib/Buffer.h"

// Coordinates include the one-pixel halo. Keep a validity bit with each
// sample so a missing tile neighbour can never influence an edge class.
static bool available(unsigned x, unsigned y, unsigned w, unsigned h, unsigned m) {
    if (y==0) return m & (x==0 ? 16u : x>w ? 32u : 4u);
    if (y>h) return m & (x==0 ? 64u : x>w ? 128u : 8u);
    return x==0 ? (m&1u)!=0 : x>w ? (m&2u)!=0 : true;
}

static unsigned char adjust(unsigned p, int offset) {
    int v=int(p)+offset;
    return v<0 ? 0 : v>255 ? 255 : v;
}

// Padded source at pitch 66. Destination pitch 64. Offsets already dequantized.
bool sao(const unsigned char src[4356], unsigned char dst[4096], unsigned w,
         unsigned h, int type, const signed char offsets[32], unsigned mask) {
    if (w<2 || h<2 || w>64 || h>64 || type < -1 || type>4) return false;
#pragma HLS INTERFACE ap_memory port=src storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=dst storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=offsets storage_type=ram_1p
    if (type<0 || type==SAO_TYPE_BO) {
        for (unsigned y=0;y<h;y++) {
            direct: for (unsigned x=0;x<w;x++) {
#pragma HLS PIPELINE II=1
                const unsigned char p=src[(y+1)*66+x+1];
                dst[y*64+x]=type<0 ? p : adjust(p,offsets[p>>3]);
            }
        }
        return true;
    }
    // Use two line delays plus the last two columns. Zero means unavailable,
    // and 256..511 are the valid 8-bit samples. The source is never modified.
    unsigned short line1[66], line2[66];
    // Vitis may still schedule speculative loads. sao_window.sv qualifies
    // RAM CE for the unavailable halo. Ignore its held data here.
    const volatile unsigned char* padded=src;
    for (unsigned y=0;y<h+2;y++) {
        unsigned tl=0,tc=0,ml=0,mc=0,bl=0,bc=0;
        edge: for (unsigned x=0;x<w+2;x++) {
#pragma HLS PIPELINE II=1
            const unsigned tr=y>1 ? line2[x] : 0;
            const unsigned mr=y>0 ? line1[x] : 0;
            unsigned br=0;
            if (available(x,y,w,h,mask)) br=256u+padded[y*66+x];
            line2[x]=mr;
            line1[x]=br;
            if (y>=2 && x>=2) {
                unsigned a,b;
                switch (type) {
                    case SAO_TYPE_EO_0:   a=ml; b=mr; break;
                    case SAO_TYPE_EO_90:  a=tc; b=bc; break;
                    case SAO_TYPE_EO_135: a=tl; b=br; break;
                    default:              a=tr; b=bl; break;
                }
                const int cls=2+(mc>a)-(mc<a)+(mc>b)-(mc<b);
                dst[(y-2)*64+x-2]=adjust(mc&255u,a && b ? offsets[cls] : 0);
            }
            tl=tc; tc=tr; ml=mc; mc=mr; bl=bc; bc=br;
        }
    }
    return true;
}
