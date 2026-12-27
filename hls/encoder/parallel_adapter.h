#pragma once
#include "CommonLib/FixedPointQuant.h"
#include <cstdlib>

int parallel_quant(int,int,int,unsigned,unsigned,unsigned,bool,bool,const unsigned*,const unsigned*,
                   const int*,const int*,int*,const int*,const int*);

inline void packRates(const StaticRateTable& rt,int prices[512]) {
    unsigned i=0;
    for(auto& row:rt.quantCbpBits) for(auto x:row) prices[i++]=x;
    for(auto& channel:rt.sigCoeffGroupBits) for(auto& row:channel) for(auto x:row) prices[i++]=x;
    for(auto& row:rt.sigFlagBits) for(auto x:row) prices[i++]=x;
    for(auto& size:rt.lastXBits) for(auto& channel:size) for(auto x:channel) prices[i++]=x;
    for(auto& size:rt.lastYBits) for(auto& channel:size) for(auto x:channel) prices[i++]=x;
    for(auto& row:rt.greaterOneBits) for(auto x:row) prices[i++]=x;
    for(auto& row:rt.levelAbsBits) for(auto x:row) prices[i++]=x;
    if(i>512) std::abort();
}

inline void hwParallel(const TuQuantParams& p,const StaticRateTable& rt,CCoeffBuf tx,
                       CoeffBuf dst,TCoeff& sum,const QpParam& qp) {
    int prices[512]={};
    packRates(rt,prices);
    auto& cp=p.codingParameters;
    if(tx.stride!=tx.width || dst.stride!=tx.width) std::abort();
    sum=parallel_quant(p.log2TrSize,p.compID,qp.Qp,cp.scanType,cp.firstSignificanceMapContext,
                       p.qtCbfCtx,p.signDataHiding,p.useTransformSkip,cp.scan,cp.scanCG,prices,tx.buf,dst.buf,
                       prices+276,prices+324);
    if(sum<0) std::abort();
}
