#include "intra.h"

static int magnitude(int a) { return a < 0 ? -a : a; }

static Pixel smooth(Pixel prev, Pixel curr, Pixel next, int i, int end,
                    bool linear, Pixel first, Pixel last) {
#pragma HLS INLINE
    if (i == end) return curr;
    if (linear) return first + ((i*(int(last)-first)+32)>>6);
    return (prev + 2*curr + next + 2) >> 2;
}

bool hevc_intra(Pixel log2_size, Pixel mode, bool luma, bool smoothing, bool strong,
                const Pixel above[65], const Pixel left[65], const Pixel original[1024],
                Pixel prediction[1024], hls::stream<Residual>& residual) {
#pragma HLS INTERFACE axis port=residual
#pragma HLS INTERFACE ap_memory port=above
#pragma HLS INTERFACE ap_memory port=left
#pragma HLS INTERFACE ap_memory port=original
#pragma HLS INTERFACE ap_memory port=prediction
#pragma HLS INTERFACE ap_ctrl_hs port=return
    if (log2_size < 2 || log2_size > 5 || mode > 34) return false;
    const int n = 1 << log2_size;
    const int end = 2*n;
    const bool vertical = mode >= 18;
    const int direction = mode < 2 ? 0 : vertical ? mode-26 : 10-mode;
    const int index = magnitude(direction);
    static const int angles[9] = {0,2,5,9,13,17,21,26,32};
    static const int inverse[9] = {0,4096,1638,910,630,482,390,315,256};
    const int angle = direction < 0 ? -angles[index] : angles[index];
    const int threshold = n == 4 ? 10 : n == 8 ? 7 : n == 16 ? 1 : 0;
    const bool filter = luma && smoothing && mode != 1 &&
        magnitude(mode-10) > threshold && magnitude(mode-26) > threshold;
    const bool linear = strong && n == 32 &&
        magnitude(above[64]+above[0]-2*above[32]) < 8 &&
        magnitude(left[64]+left[0]-2*left[32]) < 8;

    Pixel top[65], side[65], mainRef[97];
    const Pixel corner = filter && !linear ?
        (left[1]+2*above[0]+above[1]+2)>>2 : above[0];
    top[0] = side[0] = mainRef[32] = corner;
    int sum = 0;
    // Shift one sample per cycle, reusing the two previous reads.
    Pixel a0=above[0], b0=left[0], a1=above[1], b1=left[1];
    const Pixel first=a0, lastA=linear ? above[64] : 0, lastB=linear ? left[64] : 0;
references:
    for (int i=1; i<=end; ++i) {
#pragma HLS LOOP_TRIPCOUNT min=8 max=64
#pragma HLS PIPELINE II=1
        Pixel a2 = i<end ? above[i+1] : a1;
        Pixel b2 = i<end ? left[i+1] : b1;
        Pixel a = filter ? smooth(a0,a1,a2,i,end,linear,first,lastA) : a1;
        Pixel b = filter ? smooth(b0,b1,b2,i,end,linear,first,lastB) : b1;
        a0=a1; a1=a2;
        b0=b1; b1=b2;
        top[i] = a;
        side[i] = b;
        mainRef[32+i] = vertical ? a : b;
        if (i<=n) sum += a+b;
    }
    // Offset 32 leaves space for negative projected coordinates.
extend:
    for (int k=1; k < -((n*angle)>>5); ++k) {
#pragma HLS LOOP_TRIPCOUNT min=0 max=31
#pragma HLS PIPELINE II=1
        int j = (128+k*inverse[index])>>8;
        mainRef[32-k] = vertical ? side[j] : top[j];
    }
    const int dc = (sum+n)>>(log2_size+1);
    const bool edge = luma && n<=16;
    const int tr = top[n+1], bl = side[n+1];
pixels:
    for (int p=0; p<n*n; ++p) {
#pragma HLS LOOP_TRIPCOUNT min=16 max=1024
#pragma HLS PIPELINE II=1
        int x = p & (n-1), y = p >> log2_size;
        int a = top[x+1], b = side[y+1];
        int value;
        if (mode == 0) {
            value = ((n-1-x)*b+(x+1)*tr+(n-1-y)*a+(y+1)*bl+n)>>(log2_size+1);
        } else if (mode == 1) {
            value = dc;
            if (edge && (x==0 || y==0))
                value = ((x==0 ? b : dc)+(y==0 ? a : dc)+2*dc+2)>>2;
        } else {
            int u = vertical ? x : y, v = vertical ? y : x;
            int delta = (v+1)*angle;
#pragma HLS BIND_OP variable=delta op=mul impl=fabric
            int frac = delta & 31;
            int base = 32+u+1+(delta>>5);
            value = mainRef[base];
            if (frac) value = ((32-frac)*value+frac*mainRef[base+1]+16)>>5;
            if (edge && angle==0 && u==0) {
                value += ((vertical ? b : a)-corner)>>1;
                value = value<0 ? 0 : value>255 ? 255 : value;
            }
        }
        prediction[p] = value;
        Residual word;
        word.data = int(original[p])-value;
        word.keep = word.strb = 3;
        word.last = p == n*n-1;
        residual.write(word);
    }
    return true;
}
