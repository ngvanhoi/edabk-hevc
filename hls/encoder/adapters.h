#pragma once
#include "EncoderLib/IntraPreAnalysis.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include <cstdlib>
#include <cstdio>
#ifdef EDABK_CU_TRACE
#include "blocks/decision/rmd_trace.h"
#endif

bool preanalysis(const unsigned char*,unsigned,unsigned,unsigned,unsigned*);
bool transfer(uint8_t*,uint8_t*,uint32_t,uint32_t,unsigned,unsigned,bool);
bool reconstruct(unsigned,unsigned,unsigned,bool,const uint8_t*,const int16_t*,const uint8_t*,uint8_t*,uint32_t&);
bool references(unsigned,bool,const unsigned char*,const bool*,unsigned char*,unsigned char*);
bool deblock(unsigned char*,int,int,unsigned,int,int,int,bool,bool);
bool sao(const unsigned char*,unsigned char*,unsigned,unsigned,int,const signed char*,unsigned);
int shortlist(int,int,int,unsigned,const unsigned*,const unsigned*,const unsigned*,unsigned*,int*);
int decide(int,unsigned,const uint64_t*,const uint64_t*,uint64_t&);

inline void requireKernel(bool ok) {
    if (!ok) {std::fprintf(stderr,"Unsupported hardware profile or invalid kernel arguments\n"); std::abort();}
}

inline void hwPre(IntraPreAnalysis& pre,const IntraPreAnalysis::CtuPreAnalysisCfg& cfg,CPelBuf orig) {
    requireKernel(cfg.ctuWidth==64 && cfg.ctuHeight==64 && cfg.maxDiff==3 &&
                  cfg.quadtreeTULog2MinSize==2 && cfg.bitDepth==8 && cfg.chromaFormat==CHROMA_420 &&
                  !cfg.intraSmoothingDisabled && cfg.useStrongIntraSmoothing);
    uint8_t plane[4096]={},tile[4096]={};
    unsigned words[4774];
    for (unsigned i=0;i<cfg.clipH;i++) for(unsigned j=0;j<cfg.clipW;j++)
        plane[i*64+j]=orig.at(j,i);
    requireKernel(transfer(plane,tile,4096,64,cfg.clipW,cfg.clipH,false));
    requireKernel(preanalysis(tile,cfg.clipW,cfg.clipH,cfg.qp,words));
#ifdef EDABK_CU_TRACE
    rmd::table(words);
#endif
    // Preserve the original edge maps for late MPM evaluation.
    pre.prepareEdges(orig.buf,orig.stride,cfg.clipW,cfg.clipH);
    auto& t=const_cast<IntraPreAnalysis::CtuPreAnalysisTable&>(pre.preAnalysisTable());
    for (int i=0;i<341;i++) {
        t.puFlags[i]=words[13*i];
        for(int j=0;j<5;j++) t.angModes[i][j]=words[13*i+1+j];
        for(int j=0;j<7;j++) t.satd[i][j]=words[13*i+6+j];
    }
    for(int i=0;i<85;i++) t.skipCuSplitByEdge[i]=words[4433+i];
    for(int i=0;i<256;i++) t.allowTs4x4[i]=words[4518+i];
}

inline void hwRecon(CPelBuf pred,CPelBuf resi,PelBuf reco,PelBuf pic,int depth) {
    uint8_t p[1024],canvas[4096];
    int16_t r[1024];
    unsigned n=pred.width,ignored;
    requireKernel(n<=32 && n==pred.height && depth==8);
    for(unsigned y=0;y<n;y++) for(unsigned x=0;x<n;x++) {
        p[y*n+x]=pred.at(x,y); r[y*n+x]=resi.at(x,y);
    }
    requireKernel(reconstruct(n,0,0,true,p,r,p,canvas,ignored));
    for(unsigned y=0;y<n;y++) for(unsigned x=0;x<n;x++)
        reco.at(x,y)=pic.at(x,y)=canvas[y*64+x];
}

inline void hwRefs(CPelBuf rec,Position origin,Size unit,const bool* flags,int depth,int delta,PelBuf ref) {
    unsigned n=(ref.width-1)/2;
    requireKernel(n<=32 && ref.width==ref.height && depth==8 && delta==0);
    uint8_t window[4225]={},top[65],left[65];
    unsigned mid=2*n/unit.width;
    if(flags[mid]) window[0]=rec.at(origin.x-1,origin.y-1);
    for(unsigned i=0;i<2*n;i++) {
        if(flags[mid-1-i/unit.height]) window[65*(i+1)]=rec.at(origin.x-1,origin.y+i);
        if(flags[mid+1+i/unit.width]) window[i+1]=rec.at(origin.x+i,origin.y-1);
    }
    requireKernel(references(n,unit.width==4,window,flags,top,left));
    for(unsigned i=0;i<=2*n;i++) {ref.at(i,0)=top[i]; ref.at(0,i)=left[i];}
}

inline void hwDbf(PelBuf rec,ChromaFormat format,int depth,int cq,int beta,int tc,
                  unsigned x,unsigned y,DeblockEdgeDir dir,ComponentID comp,unsigned strength,
                  int p,int q,unsigned len) {
    requireKernel(format==CHROMA_420 && depth==8 && strength==2 && len<=4);
    int shift=comp!=COMPONENT_Y;
    Pel* first=rec.buf+(y>>shift)*rec.stride+(x>>shift);
    int across=dir==EDGE_VER?1:rec.stride,along=dir==EDGE_VER?rec.stride:1;
    uint8_t window[32]={};
    int radius=shift?2:4;
    for(unsigned i=0;i<len;i++) for(int j=-radius;j<radius;j++)
        window[8*i+4+j]=first[int(i)*along+j*across];
    requireKernel(deblock(window,p,q,comp,cq,beta,tc,false,false));
    for(unsigned i=0;i<len;i++) for(int j=-radius;j<radius;j++)
        first[int(i)*along+j*across]=window[8*i+4+j];
}

inline void hwSao(int depth,int type,const int* offsets,CPelBuf src,Position origin,PelBuf dst,
                  const Area& ctu,const Area& sub,const SaoBoundaryAvail& a) {
    requireKernel(depth==8 && ctu.width<=64 && ctu.height<=64);
    uint8_t in[4356]={},out[4096];
    signed char delta[32];
    for(int i=0;i<32;i++) delta[i]=offsets[i];
    unsigned mask=a.left+2*a.right+4*a.above+8*a.below+16*a.aboveLeft+
                  32*a.aboveRight+64*a.belowLeft+128*a.belowRight;
    for(int y=-1;y<=int(ctu.height);y++) for(int x=-1;x<=int(ctu.width);x++) {
        int sx=ctu.x+x-origin.x,sy=ctu.y+y-origin.y;
        if(unsigned(sx)<src.width && unsigned(sy)<src.height)
            in[(y+1)*66+x+1]=src.at(sx,sy);
    }
    requireKernel(sao(in,out,ctu.width,ctu.height,type,delta,mask));
    for(unsigned y=0;y<sub.height;y++) for(unsigned x=0;x<sub.width;x++)
        dst.at(sub.x+x,sub.y+y)=out[(sub.y+y-ctu.y)*64+sub.x+x-ctu.x];
}
int partition(unsigned,unsigned,int,const uint64_t*,const uint64_t*,const unsigned*,
              const unsigned char*,const unsigned char*,unsigned*,uint64_t&,uint64_t&);

// Capture the trial tree before rollback. The hardware reducer is checked
// against the original recursive decisions before any emergency bin cap.
struct PartitionTrace {
    uint64_t bits[85]={},dist[85]={};
    unsigned flag[85]={};
    unsigned char skip[85]={},nxn[85]={};

    template<class Frame>
    int record(const Frame& f) {
        int i=IntraPreAnalysis::CtuPreAnalysisTable::puSlotIndex(f.cuArea.x&63,f.cuArea.y&63,f.cuArea.width);
        bits[i]=f.bestFracBits; dist[i]=f.bestDist;
        skip[i]=!f.canSplit || f.splitAborted;
        nxn[i]=!f.isBoundary && f.bestLeafCount && f.bestLeaves[0].partSize==SIZE_NxN;
        return i;
    }
    template<class Frame>
    void verify(const Frame& f,unsigned width,unsigned height,int qp) {
        uint64_t rate,ssd;
        unsigned tus[256];
        int count=partition(width,height,qp,bits,dist,flag,skip,nxn,tus,rate,ssd);
        requireKernel(count>0 && rate==f.bestFracBits && ssd==f.bestDist);
        int k=0;
        for (int i=0;i<f.bestLeafCount;i++) {
            const auto& leaf=f.bestLeaves[i];
            unsigned n=leaf.lumaArea.width;
            bool split=n==64 || leaf.partSize==SIZE_NxN;
            unsigned t=split?n/2:n;
            for(int q=0;q<(split?4:1);q++) {
                unsigned x=(leaf.lumaArea.x&63)+(q&1)*t,y=(leaf.lumaArea.y&63)+(q>>1)*t;
                requireKernel(k<count && (tus[k]&0xffffff)==(x|(y<<8)|(t<<16)));
                k++;
            }
        }
        requireKernel(k==count);
    }
};
