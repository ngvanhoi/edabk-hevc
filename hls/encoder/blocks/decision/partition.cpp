#include "CommonLib/RdCost.h"

// Costs are for completed, causally evaluated CU trials. Split syntax is
// supplied separately. The parent rounds the sum of rates only once.
int partition(unsigned w,unsigned h,int qp,const uint64_t leafBits[85],
              const uint64_t leafDist[85],const unsigned splitFlag[85],
              const unsigned char skip[85],const unsigned char nxn[85],
              unsigned tus[256],uint64_t& rate,uint64_t& distortion) {
    if (!w || !h || w>64 || h>64 || w%8 || h%8 || qp<0 || qp>51) return -1;
    uint64_t bits[85]={},dist[85]={};
    bool split[85]={};
    const int start[4]={0,1,5,21};
    for (int d=3;d>=0;--d) {
        int n=64>>d, pitch=1<<d;
        for (int y=0;y<pitch;y++) for (int x=0;x<pitch;x++) {
            if (x*n>=w || y*n>=h) continue;
            int slot=start[d]+y*pitch+x;
            bool boundary=(x+1)*n>w || (y+1)*n>h;
            if (!boundary) {bits[slot]=leafBits[slot]; dist[slot]=leafDist[slot];}
            if (d==3 || (!boundary && skip[slot])) continue;
            uint64_t b=boundary ? 0 : splitFlag[slot], a=0;
            for (int q=0;q<4;++q) {
                int c=start[d+1]+(2*y+(q>>1))*2*pitch+2*x+(q&1);
                b+=bits[c]; a+=dist[c];
            }
            if (boundary || FixedPointRdCost::calcRdCostFracBitsQ16(b,a,qp) <
                            FixedPointRdCost::calcRdCostFracBitsQ16(bits[slot],dist[slot],qp)) {
                split[slot]=true; bits[slot]=b; dist[slot]=a;
            }
        }
    }
    rate=bits[0]; distortion=dist[0];
    // DFS emits raster quadrants in Z order, stack peak 1+3*3.
    struct Node {unsigned x,y,d;};
    Node stack[10]={{0,0,0}};
    int sp=1,count=0;
    for (int visit=0;visit<85 && sp;visit++) {
        Node u=stack[--sp];
        unsigned n=64>>u.d;
        if (u.x>=w || u.y>=h) continue;
        int slot=start[u.d]+(u.y/n)*(1<<u.d)+u.x/n;
        if (split[slot]) {
            for (int q=3;q>=0;q--)
                stack[sp++]={u.x+(q&1)*(n/2),u.y+(q>>1)*(n/2),u.d+1};
        } else {
            bool sub=n==64 || (n==8 && nxn[slot]);
            unsigned t=sub ? n/2 : n;
            for (int q=0;q<(sub?4:1);q++)
                tus[count++]=(u.x+(q&1)*t) | ((u.y+(q>>1)*t)<<8) | (t<<16) | (unsigned(slot)<<24);
        }
    }
    return count;
}
