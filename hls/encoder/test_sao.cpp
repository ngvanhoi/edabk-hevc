// Differential tests against the unchanged Main 8-bit implementation.
#include "CommonLib/SampleAdaptiveOffset.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

bool sao(const unsigned char*,unsigned char*,unsigned,unsigned,int,const signed char*,unsigned);

int main() {
    std::mt19937 rng(311);
    std::ofstream vec("sao.vec");
    unsigned tests=0, exported=0;
    auto check=[&](int w,int h,int type,int m,bool emit) {
        unsigned char input[4356],output[4096];
        Pel src[4356],gold[4096];
        int delta[32];
        signed char offsets[32];
        for (int j=0;j<4356;j++) src[j]=input[j]=rng()&255;
        for (int j=0;j<32;j++) delta[j]=offsets[j]=int(rng()%15)-7;
        SaoBoundaryAvail a{bool(m&1),bool(m&2),bool(m&4),bool(m&8),
                           bool(m&16),bool(m&32),bool(m&64),bool(m&128)};
        Area box(0,0,w,h);
        if (type>=0) SampleAdaptiveOffset::offsetSubBlock(8,type,delta,
            CPelBuf(src,66,66,66),Position(-1,-1),PelBuf(gold,64,w,h),box,box,a);
        std::fill_n(output,4096,0xa5);
        if (!sao(input,output,w,h,type,offsets,m)) throw std::runtime_error("status");
        if (emit) {
            vec<<w<<' '<<h<<' '<<type<<' '<<m<<'\n';
            for (auto p:src) vec<<p<<' ';
            for (auto d:delta) vec<<d<<' ';
            exported++;
        }
        for (int y=0;y<64;y++) for (int x=0;x<64;x++) {
            bool live=x<w && y<h;
            int value=live ? (type<0 ? src[(y+1)*66+x+1] : gold[y*64+x]) : 0xa5;
            if (output[y*64+x]!=value) {
                std::cerr<<"mismatch w h type mask x y "<<w<<" "<<h<<" "<<type<<" "<<m<<" "<<x<<" "<<y<<"\n";
                throw std::runtime_error("SAO sample");
            }
            if (emit && live) vec<<value<<' ';
        }
        if (emit) vec<<'\n';
        tests++;
    };
    for (int type=-1;type<=4;type++) for (int m:{0,255,5,170})
        for (int n:{64,32,32}) check(n,n,type,m,true);
    for (int type=-1;type<=4;type++) for (int m=0;m<256;m++) {
        const bool emit=m==0 || m==255 || !(m&(m-1));
        check(2,2,type,m,emit);
        check(17,9,type,m,emit);
        check(63,61,type,m,emit);
    }
    if (!vec || exported!=252) return 1;
    std::cout<<"PASS C++ "<<tests<<" cases, "<<exported<<" RTL vectors\n";
}
