#pragma once
#include "EncoderLib/IntraPreAnalysis.h"

// Main 8-bit luma. Use two pixels per iteration and keep only a Hadamard
// tile. Walsh order changes the permutation/sign, preserving the L1 norm.
namespace satd {
template<int N>
inline void butterfly(short line[N]) {
#pragma HLS INLINE
    // A column coefficient fits in [-64*255, 64*255].
    for (int step=1; step<N; step*=2) {
#pragma HLS UNROLL
        for (int k=0; k<N; k++) {
#pragma HLS UNROLL
            if (!(k & step)) {
                short a=line[k], b=line[k+step];
                line[k]=a+b;
                line[k+step]=a-b;
            }
        }
    }
}

template<int N>
inline unsigned transform(const short diff[N][N]) {
#pragma HLS INLINE
    short transpose[N][N];
#pragma HLS ARRAY_PARTITION variable=transpose complete dim=1
    for (int y=0;y<N;y++) {
#pragma HLS PIPELINE II=1
        short line[N];
#pragma HLS ARRAY_PARTITION variable=line complete
        for (int x=0;x<N;x++) line[x]=diff[y][x];
        butterfly<N>(line);
        for (int x=0;x<N;x++) transpose[y][x]=line[x];
    }
    unsigned sum=0;
    for (int x=0;x<N;x++) {
#pragma HLS PIPELINE II=1
        short line[N];
#pragma HLS ARRAY_PARTITION variable=line complete
        for (int y=0;y<N;y++) line[y]=transpose[y][x];
        butterfly<N>(line);
        unsigned col=0;
        for (int y=0;y<N;y++) col+=line[y]<0 ? -line[y] : line[y];
        sum+=col;
    }
    return N==4 ? (sum+1)>>1 : (sum+2)>>2;
}

// References are already padded and filtered by initOrigIntraPattern.
inline unsigned evaluate(CPelBuf orig, const IntraPredictionScratch& scratch,
                         int mode, bool filter) {
#pragma HLS INLINE off
    const int n=orig.width, pitch=2*n+1;
    const int logSize=n==4?2:n==8?3:n==16?4:n==32?5:6;
    const bool vertical=mode>=18;
    const int dir=mode<2?0:vertical?mode-26:10-mode;
    const int idx=dir<0?-dir:dir;
    static const int angles[9]={0,2,5,9,13,17,21,26,32};
    static const int inverse[9]={0,4096,1638,910,630,482,390,315,256};
    const int angle=dir<0?-angles[idx]:angles[idx];
    Pel top[129],left[129],mainRef[2][193];
#pragma HLS ARRAY_PARTITION variable=mainRef complete dim=1
    int dcSum=0;
    for (int i=0;i<=2*n;i++) {
#pragma HLS PIPELINE II=1
        Pel a=filter?scratch.filteredRef[i]:scratch.unfilteredRef[i];
        Pel b=filter?scratch.filteredRef[i*pitch]:scratch.unfilteredRef[i*pitch];
        top[i]=a;
        left[i]=b;
        mainRef[0][64+i]=mainRef[1][64+i]=vertical?a:b;
        if (i && i<=n) dcSum+=a+b;
    }
    for (int i=1;i < -((n*angle)>>5);i++) {
#pragma HLS PIPELINE II=1
        int j=(128+i*inverse[idx])>>8;
        mainRef[0][64-i]=mainRef[1][64-i]=vertical?left[j]:top[j];
    }
    const int dc=(dcSum+n)>>(logSize+1);
    const int tr=top[n+1], bl=left[n+1], corner=top[0];
    const int size=n==4?4:8;
    unsigned total=0;
    for (int by=0;by<n;by+=size) for (int bx=0;bx<n;bx+=size) {
        short small[4][4],large[8][8];
#pragma HLS ARRAY_PARTITION variable=small complete dim=2
#pragma HLS ARRAY_PARTITION variable=large complete dim=2
        for (int p=0;p<size*size;p+=2) {
#pragma HLS PIPELINE II=1
          for (int lane=0;lane<2;lane++) {
#pragma HLS UNROLL
            const int dx=(p&(size-1))+lane, dy=p>>(n==4?2:3);
            const int x=bx+dx,y=by+dy;
            const int a=top[x+1], b=left[y+1];
            int pred;
            if (mode==0) {
                pred=((n-1-x)*b+(x+1)*tr+(n-1-y)*a+(y+1)*bl+n)>>(logSize+1);
            } else if (mode==1) {
                pred=dc;
                if (n<=16 && (!x || !y))
                    pred=((x?dc:b)+(y?dc:a)+2*dc+2)>>2;
            } else {
                const int u=vertical?x:y, v=vertical?y:x;
                const int delta=(v+1)*angle;
                const int frac=delta&31, pos=65+u+(delta>>5);
                int first=mainRef[lane][pos];
                pred=frac?((32-frac)*first+frac*mainRef[lane][pos+1]+16)>>5:first;
                if (!angle && !u && n<=16) {
                    pred+=((vertical?b:a)-corner)>>1;
                    pred=pred<0?0:pred>255?255:pred;
                }
            }
            short residual=orig.at(x,y)-pred;
            if (n==4) small[dy][dx]=residual;
            else large[dy][dx]=residual;
          }
        }
        total+=n==4?transform<4>(small):transform<8>(large);
    }
    return total;
}
} // namespace satd
