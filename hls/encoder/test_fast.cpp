#include "parallel_adapter.h"
#include "blocks/preanalysis/satd.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/RdCost.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <random>

bool preanalysis(const unsigned char*,unsigned,unsigned,unsigned,unsigned*);

// The staged class is renamed at compile time so its symbols cannot replace
// the golden implementation during static linking.
static int checkTables(std::mt19937& rng) {
    unsigned table[4774];
    unsigned char bytes[4096];
    Pel pixels[4096];
    int cases=0;
    for (int qp=0;qp<=51;qp++) for (int pattern=0;pattern<6;pattern++) {
        IntraPreAnalysis model;
        IntraPredictionScratch scratch;
        IntraPreAnalysis::CtuPreAnalysisCfg cfg;
        cfg.qp=qp;
        if (pattern==3) {
            cfg.clipW=8*(1+rng()%8);
            cfg.clipH=8*(1+rng()%8);
        }
        for (int i=0;i<4096;i++) {
            int x=i%64, y=i/64;
            pixels[i]=bytes[i]=pattern==0?qp*5:pattern==1?((x+y)&1)*255:
                               pattern==2?(x*(qp%9)+y*(qp%13))%256:rng()%256;
            if (pattern>=4 && (!x || !y))
                pixels[i]=bytes[i]=(pattern==5 && i==63) ? 73 : 72;
        }
        model.runCtuPreAnalysis(cfg,pixels,64,scratch);
        const auto& t=model.preAnalysisTable();
        std::fill_n(table,4774,~0u);
        assert(preanalysis(bytes,cfg.clipW,cfg.clipH,qp,table));
        for (int i=0;i<341;i++) {
            assert(table[13*i]==unsigned(t.isValid(i)));
            for (int j=0;j<5;j++)
                assert(table[13*i+1+j]==(t.isValid(i)?unsigned(t.angModes[i][j]):0u));
            for (int j=0;j<7;j++)
                assert(table[13*i+6+j]==(t.isValid(i)?t.satd[i][j]:0u));
        }
        for (int i=0;i<85;i++) assert(table[4433+i]==t.skipCuSplitByEdge[i]);
        for (int i=0;i<256;i++) assert(table[4518+i]==t.allowTs4x4[i]);
        cases++;
    }
    return cases;
}

// Always link the original reference libraries and a separately named staged
// quantizer. Exercise short scans immediately after dense blocks of other sizes.
static int checkQuant(std::mt19937& rng, std::ofstream& vectors) {
    int cases=0;
    for (int qp=0;qp<=51;qp++) {
        StaticRateTable rt;
        rt.initForIntraQp(qp);
        for (int c=0;c<3;c++) for (int pattern=0;pattern<7;pattern++)
        for (int s=5;s>=2;s--) {
            const int n=1<<s;
            TuQuantParams p{};
            p.log2TrSize=s;
            p.compID=ComponentID(c);
            p.qtCbfCtx=(qp+pattern)%5;
            p.signDataHiding=(qp+pattern)%2;
            p.useTransformSkip=s==2 && (pattern&1);
            auto scan=n<=(c?4:8)?COEFF_SCAN_TYPE((qp+pattern)%3):SCAN_DIAG;
            getTUEntropyCodingParameters(p.codingParameters,n,n,p.compID,scan,false);
            QpParam q(qp,c?CHANNEL_TYPE_CHROMA:CHANNEL_TYPE_LUMA,0,0,CHROMA_420);
            TCoeff src[1024]={},gold[1024],result[1024];
            std::fill_n(result,1024,0x123456);
            const int threshold=((1<<(20-s+q.per))+g_quantScales[q.rem]-1)/g_quantScales[q.rem];
            for (int k=0;k<n*n;k++) {
                int level=0;
                switch (pattern) {
                case 0: level=int(rng()%65536)-32768; break;
                case 1: level=0; break;
                case 2: level=k==0?threshold:threshold-1; break;
                case 3: level=k==15?-threshold:0; break;
                case 4: level=k==n*n-1?threshold+1:0; break;
                case 5: level=k<11?int(rng()%2049)-1024:0; break;
                default: level=(rng()%8==0)?int(rng()%1025)-512:0;
                }
                src[p.codingParameters.scan[k]]=level;
            }
            TCoeff a=0,b=0;
            CCoeffBuf input(src,n,n,n);
            quantIntParallelRdoq(p,rt,input,CoeffBuf(gold,n,n,n),a,q);
            hwParallel(p,rt,input,CoeffBuf(result,n,n,n),b,q);
            assert(a==b && std::equal(gold,gold+n*n,result));
            for (int i=n*n;i<1024;i++) assert(result[i]==0x123456);
            // Rotate patterns across QP/component, retaining every TU size.
            if (vectors.is_open() && pattern==(qp+2*c)%7) {
                const auto& cp=p.codingParameters;
                int prices[512]={};
                packRates(rt,prices);
                vectors<<s<<' '<<c<<' '<<q.Qp<<' '<<int(scan)<<' '<<cp.firstSignificanceMapContext
                       <<' '<<p.qtCbfCtx<<' '<<p.signDataHiding<<' '<<p.useTransformSkip<<' '<<a<<'\n';
                for (int price:prices) vectors<<price<<' ';
                for (int k=0;k<n*n/16;k++) vectors<<cp.scanCG[k]<<' ';
                for (int k=0;k<n*n;k++) vectors<<cp.scan[k]<<' '<<src[k]<<' '<<gold[k]<<'\n';
            }
            cases++;
        }
    }
    return cases;
}

static int checkSatd(std::mt19937& rng) {
    int cases=0;
    for (int pattern=0;pattern<5;pattern++) {
        Pel y[64*73],pixels[4096];
        for (int i=0;i<64*73;i++)
            y[i]=pattern==0?0:pattern==1?255:pattern==2?(i&1)*255:pattern==3?i%256:rng()%256;
        IntraPreAnalysis pre;
        IntraPredictionScratch scratch;
        pre.prepareEdges(y,73,64,64);
        for (int n=4;n<=64;n*=2) for (int corner=0;corner<(n==64?1:4);corner++) {
            int x=(corner&1)?64-n:0, row=(corner&2)?64-n:0, pitch=2*n+1;
            pre.initOrigIntraPattern(x,row,n,n,8,true,scratch);
            CPelBuf orig(y+row*73+x,73,n,n);
            PelBuf pred(pixels,n,n,n);
            for (int mode=0;mode<=34;mode++) {
                bool filter=shouldFilterIntraReferences(COMPONENT_Y,mode,n,n,CHROMA_420,false);
                auto& edge=filter?scratch.filteredRef:scratch.unfilteredRef;
                predictIntra(CPelBuf(edge.data(),pitch,pitch,pitch),pred,mode,CHANNEL_TYPE_LUMA,8,true);
                assert(satd::evaluate(orig,scratch,mode,filter)==RdCost::calcHad(8,orig,pred));
                cases++;
            }
        }
    }
    return cases;
}

int main(int argc,char** argv) {
    std::ofstream vectors;
    if (argc==2) {
        vectors.open(argv[1]);
        if (!vectors) return 1;
    }
    std::mt19937 rng(311);
    const int q=checkQuant(rng,vectors), s=checkSatd(rng), t=checkTables(rng);
    if (vectors.is_open()) {
        vectors.close();
        if (!vectors) return 1;
    }
    std::printf("PASS %d RDOQ blocks, %d fused SATDs, %d CTU tables\n",q,s,t);
}
