#pragma once
// Included only in the instrumented copies under build/. All paths are per run.
#include "EncoderLib/IntraPreAnalysis.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include <fstream>
#include <stdexcept>
#include <vector>

namespace golden {
struct Record {
    std::vector<uint32_t> data;
    void word(uint32_t v) { data.push_back(v); }
    void wide(uint64_t v) { word(v); word(v>>32); }
    void emit(unsigned type) {
        static std::ofstream files[] = {
            std::ofstream("pre.vec",std::ios::binary), std::ofstream("rdo.vec",std::ios::binary),
            std::ofstream("tq.vec",std::ios::binary), std::ofstream("cu.vec",std::ios::binary),
            std::ofstream("filter.vec",std::ios::binary)
        };
        auto& stream=files[type/10-1];
        uint32_t header[]={type,uint32_t(data.size())};
        stream.write(reinterpret_cast<const char*>(header),sizeof header);
        stream.write(reinterpret_cast<const char*>(data.data()),4*data.size());
        if(!stream) throw std::runtime_error("trace write failed");
    }
};

inline void checkPlane(CPelBuf y, unsigned w, unsigned h) {
    if(!y.buf || !w || !h || w>64 || h>64 || y.stride<int(w) ||
       w>y.width || h>y.height || uint64_t(h-1)*y.stride+w>uint64_t(y.stride)*y.height)
        throw std::runtime_error("invalid padded CTU view");
}
inline void pre(CPelBuf y, unsigned w, unsigned h, unsigned qp, unsigned addr,
                const IntraPreAnalysis::CtuPreAnalysisTable& t) {
    Record r{{addr,w,h,qp,unsigned(y.stride)}};
    for(unsigned i=0;i<h;i++) for(unsigned j=0;j<w;j++) r.word(y.at(j,i));
    for(int i=0;i<341;i++) {
        bool valid=t.isValid(i);
        r.word(valid);
        for(int j=0;j<5;j++) r.word(valid?t.angModes[i][j]:0);
        for(int j=0;j<7;j++) r.word(valid?t.satd[i][j]:0);
    }
    for(auto v:t.skipCuSplitByEdge) r.word(v);
#ifdef TRACE_22
    for(auto v:t.allowTs4x4) r.word(v);
#endif
    r.emit(10);
}

inline void dbf(PelBuf rec,ChromaFormat format,int depth,int cq,int beta,int tc,
                unsigned x,unsigned y,DeblockEdgeDir dir,ComponentID comp,unsigned strength,
                int p,int q,unsigned len) {
    int shift=comp!=COMPONENT_Y, radius=shift?2:4;
    Pel* first=rec.buf+(y>>shift)*rec.stride+(x>>shift);
    int across=dir==EDGE_VER?1:rec.stride,along=dir==EDGE_VER?rec.stride:1;
    Record r{{x,y,unsigned(dir),unsigned(comp),strength,len,unsigned(p),unsigned(q),
              unsigned(cq),unsigned(beta),unsigned(tc)}};
    auto samples=[&](){
        for(unsigned i=0;i<len;i++) for(int j=-radius;j<radius;j++)
            r.word(first[int(i)*along+j*across]);
    };
    samples();
    filterDeblockSegment(rec,format,depth,cq,beta,tc,x,y,dir,comp,strength,p,q,len);
    samples();
    r.emit(50);
}

inline void sao(int depth,int type,const int* offsets,CPelBuf src,Position origin,PelBuf dst,
                const Area& ctu,const Area& sub,const SaoBoundaryAvail& a) {
    unsigned mask=a.left+2*a.right+4*a.above+8*a.below+16*a.aboveLeft+
                  32*a.aboveRight+64*a.belowLeft+128*a.belowRight;
    Record r{{unsigned(type),mask,unsigned(ctu.x),unsigned(ctu.y),ctu.width,ctu.height,
              unsigned(sub.x),unsigned(sub.y),sub.width,sub.height}};
    for(int i=0;i<32;i++) r.word(offsets[i]);
    for(int y=-1;y<=int(ctu.height);y++) for(int x=-1;x<=int(ctu.width);x++) {
        int sx=ctu.x+x-origin.x,sy=ctu.y+y-origin.y;
        r.word(unsigned(sx)<src.width && unsigned(sy)<src.height?src.at(sx,sy):0);
    }
    SampleAdaptiveOffset::offsetSubBlock(depth,type,offsets,src,origin,dst,ctu,sub,a);
    for(unsigned y=0;y<sub.height;y++) for(unsigned x=0;x<sub.width;x++)
        r.word(dst.at(sub.x+x,sub.y+y));
    r.emit(51);
}
} // namespace golden
