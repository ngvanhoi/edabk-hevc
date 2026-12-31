#pragma once
// Shared between the temporary copies of UnitTools, FlatEncCu and IntraRdoSearch.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace rmd {
inline int left,above;
#ifdef EDABK_CU_TRACE
inline unsigned pu,late,tu[4],skip;
inline bool replay() { return std::getenv("EDABK_REF_REPLAY")!=nullptr; }
inline void begin() {
    pu=late=skip=0;
    for (auto& count:tu) count=0;
}
inline void table(const unsigned* words) {
    if (replay()) return;
    static auto f=std::fopen("table.vec","w");
    if (!f) throw std::runtime_error("Missing preanalysis table");
    for (int i=0;i<4774;i++) std::fprintf(f,"%u\n",words[i]);
}
inline void trial(unsigned n,bool ts) {
    if (n!=4 && n!=8 && n!=16 && n!=32) throw std::runtime_error("Invalid TU size");
    tu[n==4 ? 0 : n==8 ? 1 : n==16 ? 2 : 3]++;
    skip+=ts;
}
inline void finish(unsigned x,unsigned y) {
    if (replay()) return;
    static auto f=std::fopen("workload.vec","w");
    if (!f || !pu || !(tu[0]+tu[1]+tu[2]+tu[3]))
        throw std::runtime_error("Empty search");
    std::fprintf(f,"%u %u %u %u %u %u %u %u %u\n",x,y,pu,late,tu[0],tu[1],tu[2],tu[3],skip);
}
inline void modes(int qp,unsigned size,unsigned slot,unsigned missing,const unsigned* satd,
                  const unsigned* rate,const int* mpm,int k,unsigned* selected) {
    pu++;
    late+=missing;
    static auto f=replay() ? std::fopen("rtl.modes","r") : std::fopen("rmd.vec","w");
    if (!f) throw std::runtime_error("Missing RMD stream");
    if (replay()) {
        for (int i=0;i<k;i++) {
            unsigned m;
            if (std::fscanf(f,"%u",&m)!=1 || m!=selected[i]) throw std::runtime_error("RMD mismatch");
            selected[i]=m;
        }
        return;
    }
    std::fprintf(f,"%d %d %d %u %u",left,above,qp,size,slot);
    for (int i=7;i<10;i++) std::fprintf(f," %u",satd[i]);
    std::fprintf(f," %u %u %d %d %d %d",rate[0],rate[1],mpm[0],mpm[1],mpm[2],k);
    for (int i=0;i<k;i++) std::fprintf(f," %u",selected[i]);
    std::fputc('\n',f);
}
#endif
}
