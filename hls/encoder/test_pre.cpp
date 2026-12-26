#include "EncoderLib/IntraPreAnalysis.h"
#include <cassert>
#include <cstdio>
#include <random>

bool gradient(const unsigned char*,unsigned,unsigned,unsigned,unsigned,unsigned,int,unsigned char*);
unsigned score(const unsigned char*,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
int main() {
    std::mt19937 rng(311);
    unsigned char src[4096],result[262];
    Pel orig[4096];
    int checked=0;
    for(int pattern=0;pattern<4;pattern++) {
        for(int i=0;i<4096;i++) orig[i]=src[i]=pattern==0?128:pattern==1?i%64*4:rng()%256;
        IntraPreAnalysis model;
        IntraPredictionScratch scratch;
        IntraPreAnalysis::CtuPreAnalysisCfg cfg;
        if(pattern==3) {cfg.clipW=40; cfg.clipH=24;}
        model.runCtuPreAnalysis(cfg,orig,64,scratch);
        const auto& t=model.preAnalysisTable();
        for(unsigned n=64;n>=4;n/=2) for(unsigned y=0;y<64;y+=n) for(unsigned x=0;x<64;x+=n) {
            unsigned slot=t.puSlotIndex(x,y,n);
            if (!t.isValid(slot)) continue;
            assert(gradient(src,cfg.clipW,cfg.clipH,x,y,n,cfg.qp,result));
            for(int i=0;i<5;i++) assert(t.angModes[slot][i]==result[i]);
            if(n>=8) assert(t.skipCuSplitByEdge[slot]==result[5]);
            for(int i=0;i<256;i++) assert(t.allowTs4x4[i]==result[i+6]);
            for(int i=0;i<7;i++) {
                unsigned mode=i<2?i:result[i-2];
                assert(score(src,cfg.clipW,cfg.clipH,x,y,n,mode)==t.satd[slot][i]);
            }
            checked++;
        }
    }
    std::printf("PASS %d valid PU rows, %d SATDs\n",checked,7*checked);
}
