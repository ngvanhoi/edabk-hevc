#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include <fstream>
#include <random>
int main() {
    std::mt19937 rng(311);
    std::ofstream v("build/filters.vec");
    for(int qp=0;qp<52;qp++) for(int comp=0;comp<3;comp++) {
        Pel window[32];
        v<<qp<<' '<<comp<<'\n';
        for(auto& p:window){ p=100+rng()%8; v<<p<<' '; }
        filterDeblockSegment(PelBuf(window,8,8,4),CHROMA_420,8,0,0,0,comp?8:4,0,
                             EDGE_VER,ComponentID(comp),2,qp,qp,4);
        for(auto p:window) v<<p<<' ';
        v<<'\n';
    }
    for(int type=-1;type<=4;type++) for(int m:{0,255,5,170}) {
        Pel src[4356],dst[4096];
        int delta[32];
        v<<type<<' '<<m<<'\n';
        for(auto& p:src){p=rng()%256;v<<p<<' ';}
        for(auto& d:delta){d=int(rng()%15)-7;v<<d<<' ';}
        SaoBoundaryAvail a{bool(m&1),bool(m&2),bool(m&4),bool(m&8),bool(m&16),bool(m&32),bool(m&64),bool(m&128)};
        Area region(0,0,16,8);
        if(type>=0) SampleAdaptiveOffset::offsetSubBlock(8,type,delta,CPelBuf(src,66,66,66),Position(-1,-1),
            PelBuf(dst,64,16,8),region,region,a);
        for(int y=0;y<8;y++) for(int x=0;x<16;x++) v<<(type<0?src[66*(y+1)+x+1]:dst[64*y+x])<<' ';
        v<<'\n';
    }
}
