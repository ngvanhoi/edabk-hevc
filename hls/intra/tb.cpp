#include "intra.h"
#include "CommonLib/IntraPrediction.h"
#include <cstdio>
#include <random>

int main() {
    std::mt19937 rng(311);
    Pixel top[65], left[65], src[1024], pred[1024];
    Pel raw[65*65]={}, filtered[65*65]={}, expected[1024];
    hls::stream<Residual> out;
    int tests=0;
    for (int s=2; s<=5; ++s)
    for (int profile=0; profile<4; ++profile)
    for (int pattern=0; pattern<8; ++pattern)
    for (int mode=0; mode<35; ++mode) {
        int n=1<<s, w=2*n+1;
        bool y=profile!=0, smoothing=profile>=2, strong=profile==3;
        PelBuf ref(raw,w,w,w), filt(filtered,w,w,w), dst(expected,n,n,n);
        for (int i=0; i<=2*n; ++i) {
            top[i]=pattern==0 ? 128 : pattern==1 ? 96+2*i : pattern==2 ? 255*(i&1) : rng()%256;
            left[i]=pattern==0 ? 128 : pattern==1 ? 96-i : pattern==2 ? 255*(1-i%2) : rng()%256;
            if (!i) left[i]=top[i];
            ref.at(i,0)=top[i];
            ref.at(0,i)=left[i];
        }
        for (auto& v:src) v=rng()%256;
        bool use=shouldFilterIntraReferences(y?COMPONENT_Y:COMPONENT_Cb,mode,n,n,CHROMA_420,!smoothing);
        if (use) filterIntraReferences(ref,filt,8,strong);
        predictIntra(use?filt:ref,dst,mode,y?CHANNEL_TYPE_LUMA:CHANNEL_TYPE_CHROMA,8,true);
        if (!hevc_intra(s,mode,y,smoothing,strong,top,left,src,pred,out)) return 1;
        for (int i=0; i<n*n; ++i) {
            if (out.empty()) return 2;
            Residual r=out.read();
            if (pred[i]!=expected[i] || r.data.to_int()!=src[i]-expected[i] ||
                r.last.to_int()!=(i==n*n-1) || r.keep!=3 || r.strb!=3) {
                std::printf("FAIL n=%d profile=%d pattern=%d mode=%d i=%d actual=%d expected=%d\n",
                            n,profile,pattern,mode,i,pred[i],expected[i]);
                return 3;
            }
        }
        if (!out.empty()) return 4;
        ++tests;
    }
    if (hevc_intra(6,0,true,true,true,top,left,src,pred,out) ||
        hevc_intra(2,35,true,true,true,top,left,src,pred,out) || !out.empty()) return 5;
    std::printf("PASS %d blocks and invalid configurations\n",tests);
    return 0;
}
