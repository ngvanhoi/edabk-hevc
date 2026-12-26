#include "EncoderLib/IntraPreAnalysis.h"

// Return 5 directions, the CU split veto, then 256 transform-skip flags.
bool gradient(const unsigned char y[4096],unsigned w,unsigned h,unsigned x,unsigned row,
              unsigned n,int qp,unsigned char result[262]) {
    if (w>64 || h>64 || n<4 || n>64 || n>w || n>h || qp<0 || qp>51 ||
        x>w-n || row>h-n || (n&(n-1))) return false;
    Pel input[4096];
    int16_t dx[4096],dy[4096];
    for (int i=0;i<4096;i++) {
#pragma HLS PIPELINE II=1
        input[i]=y[i];
    }
    IntraPreAnalysis pre;
    pre.prepareEdges(input,64,w,h);
    for (unsigned i=row;i<row+n;i++) for (unsigned j=x;j<x+n;j++) {
        unsigned k=i*64+j;
        dx[k]=input[j?k-1:k]-input[j+1<w?k+1:k];
        dy[k]=input[i?k-64:k]-input[i+1<h?k+64:k];
    }
    unsigned modes[35]={};
    int count=pre.selectGradientAngularModes(dx,dy,w,h,Area(x,row,n,n),5,modes);
    for(int i=0;i<5;i++) result[i]=modes[i];
    unsigned d=n==64?0:n==32?1:n==16?2:3;
    result[5]=n>=8 && pre.shouldSkipCuSplitByEdgeLocal(x,row,n,d,qp);
    for(int i=0;i<256;i++) result[6+i]=pre.preAnalysisTable().allowTs4x4[i];
    return count==5;
}
