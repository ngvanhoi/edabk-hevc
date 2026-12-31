#pragma once
// Included only in the disposable FlatEncCu.cpp used to capture and replay.
#include "cu_search.h"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace search_trace {
struct Trials {
    unsigned w,h,qp;
    uint32_t orig[cu::Words],rec[cu::Banks*cu::Words];
    uint64_t rates[85],syntax[85];
    uint8_t flags[85],tree[85];
    unsigned x0,y0,previousTu;
};
static Trials trace;

template<class View>
void pack(View& view,uint32_t* dst,unsigned x,unsigned y,unsigned w,unsigned h) {
    for (unsigned c=0;c<3;c++) {
        auto block=view.planeBuf(ComponentID(c));
        unsigned s=c!=0;
        for (unsigned j=0;j<(h>>s);j++) for (unsigned i=0;i<(w>>s);i+=4) {
            uint32_t word=0;
            for (int k=0;k<4;k++) word|=uint32_t(block.at(i+k,j))<<(8*k);
            dst[cu::offset(c,(x>>s)+i,(y>>s)+j)]=word;
        }
    }
}

template<class View>
void begin(View& view,const Area& area,int qp) {
    trace={};
    trace.w=area.width; trace.h=area.height; trace.qp=qp;
    trace.x0=area.x; trace.y0=area.y;
    if (!trace.w || !trace.h || ((trace.w|trace.h)&7)) throw std::runtime_error("Expected 8-aligned CU");
    pack(view,trace.orig,0,0,trace.w,trace.h);
}

template<class View>
void candidate(View& view,const Area& a,unsigned d,bool quad,uint32_t rate) {
    unsigned x=a.x&63,y=a.y&63,id=cu::slot(x,y,d);
    if (id>=85 || (quad && d!=3)) throw std::runtime_error("Bad candidate");
    if (!rmd::replay()) {
        static auto log=std::fopen("branches.vec","w");
        unsigned total=rmd::tu[0]+rmd::tu[1]+rmd::tu[2]+rmd::tu[3];
        if (!log || total<=trace.previousTu) throw std::runtime_error("Empty CU trial");
        std::fprintf(log,"%u %u %u %u %u %d %u\n",trace.x0,trace.y0,x,y,d,int(quad),total-trace.previousTu);
        trace.previousTu=total;
    }
    trace.flags[id]|=quad ? cu::QuadValid : cu::FullValid;
    trace.rates[id]|=uint64_t(rate)<<(quad?32:0);
    pack(view,trace.rec+(quad?4:d)*cu::Words,x,y,a.width,a.height);
}

template<class Frame,class View>
void finish(const Frame& root,View& best,unsigned bins,unsigned limit) {
    auto& t=trace;
    rmd::finish(t.x0,t.y0);
    uint8_t decisions[85]={};
    uint32_t raster[1536]={};
    uint64_t bits=0,dist=0;
    int status=cu_search(t.w,t.h,t.qp,bins,limit,t.orig,t.rec,t.rates,t.syntax,t.flags,
                         decisions,raster,bits,dist);
    for (int i=0;i<85;i++) if (decisions[i]!=t.tree[i]) {
        std::fprintf(stderr,"CTU %u,%u slot %d expected %d actual %d status %d\n",
                     t.x0,t.y0,i,t.tree[i],decisions[i],status);
        throw std::runtime_error("Tree mismatch");
    }
    if (bits!=root.bestFracBits || dist!=root.bestDist ||
        status!=(bins>limit ? cu::RepairRequired : cu::Accepted)) {
        std::fprintf(stderr,"CTU %u,%u expected %llu/%llu actual %llu/%llu\n",
            t.x0,t.y0,(unsigned long long)root.bestFracBits,(unsigned long long)root.bestDist,
            (unsigned long long)bits,(unsigned long long)dist);
        throw std::runtime_error("Root RD mismatch");
    }
    bool replay=std::getenv("EDABK_REF_REPLAY")!=nullptr;
    static auto f=replay ? std::fopen("rtl.pixels","r") : std::fopen("search.vec","w");
    if (!f) throw std::runtime_error("Missing search trace");
    if (!replay) {
        std::fprintf(f,"%u %u %u %u %u %u %u %llu %llu\n",t.x0,t.y0,t.w,t.h,t.qp,bins,limit,
                     (unsigned long long)bits,(unsigned long long)dist);
        for (int i=0;i<85;i++)
            std::fprintf(f,"%x %llx %llx %x\n",t.flags[i],(unsigned long long)t.rates[i],
                         (unsigned long long)t.syntax[i],t.tree[i]);
        for (auto word:t.orig) std::fprintf(f,"%08x\n",word);
        for (auto word:t.rec) std::fprintf(f,"%08x\n",word);
    }
    if (status!=cu::Accepted) return; // keep Gen 2.2 bin repair on the host
    unsigned index=0;
    for (unsigned c=0;c<3;c++) {
        auto block=best.planeBuf(ComponentID(c));
        unsigned s=c!=0;
        for (unsigned j=0;j<(t.h>>s);j++) for (unsigned i=0;i<(t.w>>s);i+=4) {
            uint32_t word=raster[index++];
            if (replay && std::fscanf(f,"%x",&word)!=1) throw std::runtime_error("Short RTL output");
            for (int k=0;k<4;k++) {
                unsigned v=(word>>(8*k))&255;
                if (v!=unsigned(block.at(i+k,j))) throw std::runtime_error("Wrong CU pixel");
                if (replay) block.at(i+k,j)=v;
            }
        }
    }
}
}
