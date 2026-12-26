#include "CommonLib/RdCost.h"

// Rank completed luma/chroma trials using the model's Q15 fractional rate.
int decide(int qp, unsigned count, const uint64_t distortion[5],
           const uint64_t bits[5], uint64_t& cost) {
    if (qp<0 || qp>51 || !count || count>5) return -1;
    int winner=0;
    uint64_t best=~0ULL;
    for (unsigned i=0;i<count;i++) {
        uint64_t c=FixedPointRdCost::calcRdCostFracBitsQ16(bits[i],distortion[i],qp);
        if (c<best) {best=c; winner=i;}
    }
    cost=best;
    return winner;
}
