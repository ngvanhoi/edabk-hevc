#include "parallel_adapter.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Transform.h"
#include "CommonLib/IntraPrediction.h"
#include <fstream>
#include <random>
#include <iostream>

struct DQ : Quant {
    DQ(){m_uiMaxTrSize=32;}
    using Quant::dequant;
};
int main(int argc,char**){
    std::ofstream out("build/tu.vec");
    DQ dq;
    std::mt19937 rng(311);
    int diff=0, count=0;
    for (int s=2;s<=5;s++) for (int mode : {0,1,10,15,18,26,34}) {
        int qp=mode==0 ? 0 : mode==34 ? 51 : 32;
        int n=1<<s,w=2*n+1;
        Pel edge[4225]={},filtered[4225]={},orig[1024],pred[1024],res[1024],inv[1024];
        TCoeff coeff[1024],levels[1024],parallel[1024],restored[1024];
        PelBuf ref(edge,w,w,w),f(filtered,w,w,w);
        for(int i=0;i<w;i++) {ref.at(i,0)=rng()%256; ref.at(0,i)=rng()%256;}
        filterIntraReferences(ref,f,8,true);
        bool filter=shouldFilterIntraReferences(COMPONENT_Y,mode,n,n,CHROMA_420,false);
        predictIntra(filter?f:ref,PelBuf(pred,n,n,n),mode,CHANNEL_TYPE_LUMA,8,true);
        for(int i=0;i<n*n;i++) {orig[i]=rng()%256;res[i]=orig[i]-pred[i];}
        CoeffBuf tx(coeff,n,n,n),q(levels,n,n,n),deq(restored,n,n,n);
        forwardTransform2D(8,s==2,CPelBuf(res,n,n,n),tx,15);
        TuQuantParams p{};
        p.log2TrSize=s; p.useDst=s==2; p.compID=COMPONENT_Y;
        p.signDataHiding=true; p.qtCbfCtx=0;
        getTUEntropyCodingParameters(p.codingParameters,n,n,COMPONENT_Y,SCAN_DIAG,false);
        QpParam effective(qp,CHANNEL_TYPE_LUMA,0,0,CHROMA_420);
        StaticRateTable rates; rates.initForIntraQp(qp);
        TCoeff sum=0,parSum=0;
        quantIntRdoq(p,rates,tx,q,sum,effective);
        quantIntParallelRdoq(p,rates,tx,CoeffBuf(parallel,n,n,n),parSum,effective);
        diff+=!std::equal(levels,levels+n*n,parallel);
        count++;
        if(argc>1) {
            std::copy_n(parallel,n*n,levels);
            sum=parSum;
        }
        dq.dequant(p,q,deq,effective);
        inverseTransform2D(8,s==2,deq,PelBuf(inv,n,n,n),15);
        out<<s<<' '<<mode<<' '<<qp<<' '<<sum<<'\n';
        int prices[512]={};
        packRates(rates,prices);
        out<<p.codingParameters.firstSignificanceMapContext<<'\n';
        for(int v:prices) out<<v<<'\n';
        for(int i=0;i<n*n;i++) out<<p.codingParameters.scan[i]<<'\n';
        for(int i=0;i<n*n/16;i++) out<<p.codingParameters.scanCG[i]<<'\n';
        for(int i=0;i<w;i++) out<<ref.at(i,0)<<' '<<ref.at(0,i)<<'\n';
        for(int i=0;i<n*n;i++) out<<orig[i]<<' '<<levels[i]<<' '<<std::clamp(pred[i]+inv[i],0,255)<<'\n';
    }
    std::cout<<diff<<" / "<<count<<" TUs differ between sequential and parallel RDOQ\n";
}
