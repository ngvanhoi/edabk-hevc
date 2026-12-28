#pragma once
#include "CommonLib/BenchCounters.h"
#include <chrono>
#include <cstdio>
#include <cstring>

// Serial fast-mode encoder only. Each nested call is subtracted from its
// parent once. Entry/exit probes still perturb runtime, so never use this
// binary to measure production FPS.
inline const char* profNames[] = {/*NAMES*/};
struct ProfTotals {
    static constexpr int N=sizeof(profNames)/sizeof(*profNames);
    long long elapsed[N]{}, self[N]{}, calls[N]{};
    std::FILE* ctu=std::fopen("ctu.csv","w");
    ProfTotals(){ std::fprintf(ctu,"ctu,tile,tu,tu_pixels,satd_pixels,n4,n8,n16,n32\n"); }
    ~ProfTotals(){
        std::fclose(ctu);
        auto f=std::fopen("stages.csv","w");
        std::fprintf(f,"function,calls,inclusive_ns,exclusive_ns\n");
        for(int i=0;i<N;++i)
            std::fprintf(f,"%s,%lld,%lld,%lld\n",profNames[i],calls[i],elapsed[i],self[i]);
        std::fclose(f);
    }
};
inline ProfTotals profTotals;
struct ProfScope {
    using Clock=std::chrono::steady_clock;
    inline static ProfScope* active=nullptr;
    ProfScope* parent=active;
    long long children=0;
    int index;
    Clock::time_point start;
    explicit ProfScope(int id):index(id),start(Clock::now()){active=this;}
    ~ProfScope(){
        auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        if(parent) parent->children+=ns;
        active=parent;
        if(!parent && std::strcmp(profNames[index],"encodeFrame")) return;
        profTotals.elapsed[index]+=ns;
        profTotals.self[index]+=ns-children;
        ++profTotals.calls[index];
        if(!std::strcmp(profNames[index],"runStage1Intra")){
            auto& c=BenchCounters::instance();
            auto n=c.curCtuTuCountBySize;
            std::fprintf(profTotals.ctu,"%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                         c.ctuCalls,c.curCtuTileIdx,c.curCtuTuCalls,c.curCtuTuSamples,
                         c.curCtuSatdSamples,n[0],n[1],n[2],n[3]);
        }
    }
};
