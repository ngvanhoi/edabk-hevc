#include "EncoderLib/IntraPreAnalysis.h"
#include <fstream>
#include <random>
int main(){
    std::ofstream v("build/pre.vec");
    std::mt19937 rng(311);
    for (int j=0;j<4;j++) {
        IntraPreAnalysis stage;
        IntraPredictionScratch scratch;
        IntraPreAnalysis::CtuPreAnalysisCfg cfg;
        cfg.clipW=j==0?8:j==1?16:64;
        cfg.clipH=j==0?8:j==1?24:64;
        cfg.qp=j==0?0:j==1?51:32;
        v<<cfg.clipW<<' '<<cfg.clipH<<' '<<cfg.qp<<'\n';
        Pel y[4096];
        for (auto& p:y) {p=j==2?128:rng()%256; v<<p<<'\n';}
        stage.runCtuPreAnalysis(cfg,y,64,scratch);
        const auto& t=stage.preAnalysisTable();
        for (int i=0;i<341;i++) {
            v<<int(t.puFlags[i])<<'\n';
            for(auto m:t.angModes[i]) v<<int(m)<<'\n';
            for(auto d:t.satd[i]) v<<d<<'\n';
        }
        for(auto f:t.skipCuSplitByEdge) v<<int(f)<<'\n';
        for(auto f:t.allowTs4x4) v<<int(f)<<'\n';
    }
}
