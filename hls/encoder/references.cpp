#include "CommonLib/IntraPrediction.h"

// Window origin is (1,1). Caller supplies the winning pre-filter samples
// and availability flags ordered bottom-left to top-right, including TL.
bool references(unsigned n, bool luma, const unsigned char window[4225],
                const bool flags[33], unsigned char top[65], unsigned char left[65]) {
    if (n<4 || n>32 || (n&(n-1)) || (!luma && n>16)) return false;
    Pel src[4225], ref[4225];
    for (unsigned i=0;i<=2*n;i++) {
        src[i]=window[i]; src[i*65]=window[i*65];
    }
    unsigned unit=luma ? 4 : 2;
    prepareIntraReferences(CPelBuf(src,65,65,65),Position(1,1),Size(unit,unit),flags,8,0,
                           PelBuf(ref,65,2*n+1,2*n+1));
    for (unsigned i=0;i<=2*n;i++) {
        top[i]=ref[i]; left[i]=ref[65*i];
    }
    return true;
}
