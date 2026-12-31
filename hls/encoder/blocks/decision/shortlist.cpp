#include "CommonLib/RdCost.h"

// Negative neighbors are unavailable. Caller masks tile/slice and top CTU boundaries.
// The final three SATDs correspond to MPM 0..2, only missing modes consume them.
int shortlist(int left, int above, int qp, unsigned size, const unsigned angles[5],
              const unsigned satd[10], const unsigned rate[2], unsigned modes[3],
              int mpm[3]) {
    if (qp<0 || qp>51 || left>34 || above>34 || size<4 || size>64 || (size&(size-1))) return 0;
    if (left<0) left=1;
    if (above<0) above=1;
    if (left==above) {
        mpm[0]=left>1 ? left : 0;
        mpm[1]=left>1 ? ((left+29)&31)+2 : 1;
        mpm[2]=left>1 ? ((left-1)&31)+2 : 26;
    } else {
        mpm[0]=left;
        mpm[1]=above;
        mpm[2]=left && above ? 0 : left+above<2 ? 26 : 1;
    }
    const int k=size==8 ? 3 : 2;
    uint64_t costs[3]={~0ULL,~0ULL,~0ULL};
    unsigned best[3]={};
    uint64_t used=0;
    for (int i=0;i<10;i++) {
        unsigned m=i<2 ? i : i<7 ? angles[i-2] : mpm[i-7];
        if (m>34) return 0;
        if ((used>>m)&1) continue;
        used |= 1ULL<<m;
        bool first=int(m)==mpm[0];
        bool predicted=first || int(m)==mpm[1] || int(m)==mpm[2];
        unsigned bits=rate[predicted]+((first ? 1u : predicted ? 2u : 5u)<<15);
        uint64_t cost=FixedPointRdCost::calcRmdCostFracBitsQ12(satd[i],bits,qp);
        // Insert after equal costs, preserving order of the earlier candidates.
        int pos=0;
        for (int j=0;j<k;j++) if (cost>=costs[j]) ++pos;
        if (pos<k) {
            for (int j=k-1;j>pos;j--) {
                costs[j]=costs[j-1]; best[j]=best[j-1];
            }
            costs[pos]=cost; best[pos]=m;
        }
    }
    for (int j=0;j<k;j++) modes[j]=best[j];
    return k;
}
