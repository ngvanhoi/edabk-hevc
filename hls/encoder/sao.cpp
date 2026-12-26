#include "sao.inc"

// Padded source at pitch 66. Destination pitch 64. Offsets already dequantized.
bool sao(const unsigned char src[4356], unsigned char dst[4096], unsigned w,
         unsigned h, int type, const signed char offsets[32], unsigned mask) {
    if (w<2 || h<2 || w>64 || h>64 || type < -1 || type>4) return false;
    Pel in[4356], out[4096];
    int delta[32];
    for (int i=0;i<32;i++) delta[i]=offsets[i];
    for (int i=0;i<4356;i++) in[i]=src[i];
    SaoBoundaryAvail a{bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8),
                       bool(mask&16),bool(mask&32),bool(mask&64),bool(mask&128)};
    Area region(0,0,w,h);
    if (type>=0)
        offsetSubBlock(8,type,delta,CPelBuf(in,66,66,66),Position(-1,-1),
                       PelBuf(out,64,w,h),region,region,a);
    for (unsigned y=0;y<h;y++)
        for (unsigned x=0;x<w;x++)
            dst[y*64+x]=type<0 ? in[(y+1)*66+x+1] : out[y*64+x];
    return true;
}
