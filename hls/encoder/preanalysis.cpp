#include "EncoderLib/IntraPreAnalysis.h"

// 341 rows of 13 words (valid, 5 directions, 7 SATDs), then skip and TS masks.
bool preanalysis(const unsigned char y[4096], unsigned width, unsigned height,
                 unsigned qp, unsigned table[4774]) {
#pragma HLS INTERFACE ap_memory port=y
#pragma HLS INTERFACE ap_memory port=table
    if (!width || width>64 || !height || height>64 || qp>51) return false;
    Pel pixels[4096];
    for (int i=0;i<4096;++i) {
#pragma HLS PIPELINE II=1
        pixels[i]=y[i];
    }
    IntraPreAnalysis stage;
    IntraPredictionScratch scratch;
    IntraPreAnalysis::CtuPreAnalysisCfg cfg;
    cfg.clipW=width;
    cfg.clipH=height;
    cfg.qp=qp;
    stage.runCtuPreAnalysis(cfg,pixels,64,scratch);
    const auto& t=stage.preAnalysisTable();
    for (int i=0;i<341;++i) {
        table[13*i]=t.puFlags[i];
        for (int j=0;j<5;++j) table[13*i+1+j]=t.puFlags[i] ? t.angModes[i][j] : 0;
        for (int j=0;j<7;++j) table[13*i+6+j]=t.puFlags[i] ? t.satd[i][j] : 0;
    }
    for (int i=0;i<85;++i) table[4433+i]=t.skipCuSplitByEdge[i];
    for (int i=0;i<256;++i) table[4518+i]=t.allowTs4x4[i];
    return true;
}
