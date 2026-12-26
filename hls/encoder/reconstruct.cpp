#include <stdint.h>

// Commit a winning TU into the component canvas. A trial may be scored
// without exposing its reconstruction to subsequent prediction.
bool reconstruct(unsigned n, unsigned x, unsigned y, bool commit,
                 const uint8_t pred[1024], const int16_t inverse[1024],
                 const uint8_t original[1024], uint8_t canvas[4096],
                 uint32_t& sse) {
    if (n<4 || n>32 || (n&(n-1)) || x>64-n || y>64-n) return false;
    uint32_t sum=0;
    for (unsigned i=0;i<n;i++)
        for (unsigned j=0;j<n;j++) {
#pragma HLS PIPELINE II=1
            unsigned p=i*n+j;
            int v=int(pred[p])+int(inverse[p]);
            v=v<0 ? 0 : v>255 ? 255 : v;
            int d=original[p]-v;
            sum+=d*d;
            if (commit) canvas[(y+i)*64+x+j]=v;
        }
    sse=sum;
    return true;
}
