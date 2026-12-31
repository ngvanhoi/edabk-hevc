#include <cassert>
#include <cstdio>
#include <random>
#include "CommonLib/RdCost.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "blocks/decision/shortlist.cpp"
#include "blocks/decision/decide.cpp"
#include "blocks/decision/partition.cpp"
#include "blocks/reconstruction/references.cpp"
#include "blocks/reconstruction/reconstruct.cpp"
#include "blocks/dma/transfer.cpp"
#include "blocks/filters/deblock.cpp"
bool sao(const unsigned char*,unsigned char*,unsigned,unsigned,int,const signed char*,unsigned);

int main() {
    std::mt19937 rng(311);
    unsigned char src[4356], dst[4096], tile[4096];
    Pel window[4356], expected[4096];
    for (int i=0;i<4356;i++) window[i]=src[i]=rng()%256;
    for (unsigned w: {8u,32u,64u}) {
        assert(transfer(src,tile,4356,66,w,64,false));
        assert(transfer(dst,tile,4096,64,w,64,true));
        for (int i=0;i<64;i++) for (unsigned j=0;j<w;j++) assert(dst[i*64+j]==src[i*66+j]);
    }
    assert(!transfer(dst,tile,4095,64,64,64,true));
    assert(!transfer(dst,tile,4096,0xffffffff,64,64,true));
    for (int t=-1;t<5;t++) for (int m=0;m<256;m++) {
        signed char offsets[32]; int delta[32];
        for (int i=0;i<32;i++) delta[i]=offsets[i]=int(rng()%15)-7;
        SaoBoundaryAvail a{bool(m&1),bool(m&2),bool(m&4),bool(m&8),bool(m&16),bool(m&32),bool(m&64),bool(m&128)};
        Area region(0,0,32,16);
        assert(sao(src,dst,32,16,t,offsets,m));
        if (t>=0) SampleAdaptiveOffset::offsetSubBlock(8,t,delta,CPelBuf(window,66,66,66),Position(-1,-1),
            PelBuf(expected,64,32,16),region,region,a);
        for(int y=0;y<16;y++) for(int x=0;x<32;x++)
            assert(dst[64*y+x]==(t<0 ? src[(y+1)*66+x+1] : expected[64*y+x]));
    }
    for (int qp=0;qp<52;qp++) {
        for(int c=0;c<3;c++) for(int mask=0;mask<4;mask++) {
            for(int i=0;i<32;i++) expected[i]=dst[i]=120+rng()%10;
            filterDeblockSegment(PelBuf(expected,4,4,8),CHROMA_420,8,0,0,0,0,c?8:4,
                                 EDGE_HOR,ComponentID(c),2,qp,qp,4,mask&1,mask&2);
            for(int y=0;y<4;y++) for(int x=0;x<8;x++) tile[y*8+x]=dst[x*4+y];
            assert(deblock(tile,qp,qp,c,0,0,0,mask&1,mask&2));
            for(int y=0;y<4;y++) for(int x=0;x<8;x++) assert(tile[y*8+x]==expected[x*4+y]);
        }
        uint64_t bits[5]={32000,32000,48000,65536,65536},dist[5]={1,1,5,5,6},cost;
        assert(decide(qp,5,dist,bits,cost)==0);
        assert(cost==FixedPointRdCost::calcRdCostFracBitsQ16(bits[0],1,qp));
        unsigned angles[5]={10,26,18,6,14},satd[10]={},rate[2]={0,0},modes[3]; int mpm[3];
        assert(shortlist(10,10,qp,8,angles,satd,rate,modes,mpm)==3);
        assert(modes[0]==10 && modes[1]==9 && modes[2]==11);
    }
    for(unsigned n=4;n<=32;n*=2) {
        int16_t inv[1024]; uint32_t sse=0,check=0;
        for(unsigned i=0;i<n*n;i++) inv[i]=int(rng()%1024)-512;
        assert(reconstruct(n,64-n,64-n,true,src,inv,src+1024,dst,sse));
        for(unsigned i=0;i<n*n;i++) {
            int v=std::clamp(int(src[i])+inv[i],0,255),d=v-src[1024+i];
            check+=d*d;
            assert(dst[(64-n+i/n)*64+64-n+i%n]==v);
        }
        assert(check==sse);
        for(int j=0;j<50;j++) {
            bool flags[33]; for(bool& f:flags) f=j && (rng()&1);
            unsigned char top[65],left[65]; Pel ref[4225];
            bool luma=n==32 || j%2;
            int u=luma?4:2;
            prepareIntraReferences(CPelBuf(window,65,65,65),Position(1,1),Size(u,u),flags,8,0,PelBuf(ref,65,2*n+1,2*n+1));
            assert(references(n,luma,src,flags,top,left));
            for(unsigned i=0;i<=2*n;i++) assert(top[i]==ref[i] && left[i]==ref[i*65]);
        }
    }
    uint64_t b[85]={},d[85]={},r,s;
    unsigned f[85]={},tus[256]; unsigned char skip[85]={},nxn[85]={};
    assert(partition(64,64,32,b,d,f,skip,nxn,tus,r,s)==4);
    for(int i=0;i<21;i++) d[i]=10000;
    for(int i=21;i<85;i++) nxn[i]=1;
    for(int w=8;w<=64;w+=8) for(int h=8;h<=64;h+=8) {
        bool covered[256]={};
        int count=partition(w,h,32,b,d,f,skip,nxn,tus,r,s);
        assert(count==w*h/16);
        for(int i=0;i<count;i++) {
            unsigned x=tus[i]&255,y=(tus[i]>>8)&255;
            assert(x<unsigned(w) && y<unsigned(h) && ((tus[i]>>16)&255)==4 && !covered[y*4+x/4]);
            covered[y*4+x/4]=true;
        }
    }
    puts("PASS transfer, SAO, DBF, RDO, MPM, reconstruction, references, partition");
}
