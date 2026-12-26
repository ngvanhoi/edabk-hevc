#include "EncoderLib/IntraPreAnalysis.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/RdCost.h"

// Single PU scoring engine. Also used for late MPM candidates.
unsigned score(const unsigned char y[4096], unsigned w, unsigned h,
               unsigned x, unsigned row, unsigned n, unsigned mode) {
    if (!w || w>64 || !h || h>64 || n<4 || n>64 || n>w || n>h ||
        x>w-n || row>h-n || (n&(n-1)) || mode>34) return ~0u;
    Pel input[4096];
    for (int i=0;i<4096;i++) input[i]=y[i];
    IntraPreAnalysis pre;
    IntraPredictionScratch scratch;
    pre.prepareEdges(input,64,w,h);
    pre.initOrigIntraPattern(x,row,n,n,8,true,scratch);
    const unsigned pitch=2*n+1;
    Pel line[129*129];
    bool filter=shouldFilterIntraReferences(COMPONENT_Y,mode,n,n,CHROMA_420,false);
    for (unsigned i=0;i<pitch;i++) {
        line[i]=filter?scratch.filteredRef[i]:scratch.unfilteredRef[i];
        line[i*pitch]=filter?scratch.filteredRef[i*pitch]:scratch.unfilteredRef[i*pitch];
    }
    PelBuf pred(scratch.pred.data(),n,n,n);
    predictIntra(CPelBuf(line,pitch,pitch,pitch),pred,mode,CHANNEL_TYPE_LUMA,8,true);
    return RdCost::calcHad(8,CPelBuf(input+row*64+x,64,n,n),pred);
}
