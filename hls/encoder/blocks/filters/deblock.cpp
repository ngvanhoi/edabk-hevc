#include "CommonLib/DeblockingFilter.h"

// Normalize either edge orientation to four rows of p3..p0,q0..q3.
bool deblock(unsigned char window[32], int p, int q, unsigned component,
             int chromaOffset, int beta, int tc, bool disableP, bool disableQ) {
    if (p<0 || q<0 || p>51 || q>51 || component>2 ||
        chromaOffset < -12 || chromaOffset>12 || beta < -6 || beta>6 || tc < -6 || tc>6) return false;
    Pel buf[32];
    for (int i=0;i<32;i++) buf[i]=window[i];
    filterDeblockSegment(PelBuf(buf,8,8,4),CHROMA_420,8,chromaOffset,beta,tc,
                         component ? 8 : 4,0,EDGE_VER,ComponentID(component),2,p,q,4,disableP,disableQ);
    for (int i=0;i<32;i++) window[i]=buf[i];
    return true;
}
