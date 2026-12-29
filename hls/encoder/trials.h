#pragma once
#include "parallel_adapter.h"
#include <fstream>
#include <stdexcept>

inline unsigned long long& trialOffset() {
    static unsigned long long offset=0;
    return offset;
}

inline bool& pairNextTrial() {
    static bool pair=false;
    return pair;
}

inline void recordTrial(const TuQuantParams& p,const StaticRateTable& rt,int qp,int effective,
                        unsigned mode,const Pel* edge,CPelBuf original,CCoeffBuf levels,
                        CPelBuf reconstructed,int sum) {
    if (!std::getenv("EDABK_HW_CAPTURE")) return;
    static std::ofstream out("tu.vec");
    static std::ofstream pairs("tu.pairs");
    ++trialOffset();
    pairs<<pairNextTrial()<<'\n';
    pairNextTrial()=false;
    if (!pairs) throw std::runtime_error("Failed to record TU pairing");
    auto& c=p.codingParameters;
    int n=original.width,prices[512]={};
    packRates(rt,prices);
    out<<"TU "<<p.log2TrSize<<' '<<mode<<' '<<qp<<' '<<sum<<' '<<effective<<' '<<p.compID
       <<' '<<c.scanType<<' '<<p.qtCbfCtx<<' '<<p.signDataHiding<<' '<<p.useTransformSkip
       <<' '<<(p.useTransformSkip && p.rotateResidual)<<' '<<(p.useDst && n==4 && !p.useTransformSkip)<<'\n';
    out<<c.firstSignificanceMapContext<<'\n';
    for(int v:prices) out<<v<<'\n';
    for(int i=0;i<n*n;i++) out<<c.scan[i]<<'\n';
    for(int i=0;i<n*n/16;i++) out<<c.scanCG[i]<<'\n';
    for(int i=0;i<=2*n;i++) out<<edge[i]<<' '<<edge[i*(2*n+1)]<<'\n';
    for(int y=0;y<n;y++) for(int x=0;x<n;x++)
        out<<original.at(x,y)<<' '<<levels.at(x,y)<<' '<<reconstructed.at(x,y)<<'\n';
    if(!out) throw std::runtime_error("Failed to capture TU");
}

inline bool loadTrial(CoeffBuf levels,PelBuf reco,PelBuf pic,TCoeff& sum) {
    if(!std::getenv("EDABK_HW_REPLAY")) return false;
    static std::ifstream in("trial.out");
    unsigned count;
    if(!(in>>count>>sum) || count!=levels.area()) throw std::runtime_error("Trial order mismatch");
    for(unsigned y=0;y<levels.height;y++) for(unsigned x=0;x<levels.width;x++){
        if(!(in>>levels.at(x,y)>>reco.at(x,y))) throw std::runtime_error("Missing sample");
        pic.at(x,y)=reco.at(x,y);
    }
    return true;
}
