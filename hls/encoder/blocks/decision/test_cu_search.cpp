#include "cu_search.h"
#include <cassert>
#include <cstdio>

namespace {
uint32_t orig[1536],rec[7680],out[1536];
uint8_t flags[85],tree[85];
uint64_t rates[85],syntax[85],bits,dist;

int run(unsigned w=8,unsigned h=8,int qp=32,unsigned bins=7) {
    return cu_search(w,h,qp,bins,7,orig,rec,rates,syntax,flags,tree,out,bits,dist);
}
}

int main() {
    using namespace cu;
    assert(run(0)==Invalid && run(9)==Invalid && run(8,72)==Invalid);
    assert(run(8,8,-1)==Invalid && run(8,8,52)==Invalid);
    unsigned i=slot(0,0,3);
    assert(run()==Invalid);
    flags[i]=FullValid;
    assert(run()==Invalid); // no NxN and no early stop
    flags[i]|=QuadValid;
    assert(run()==Accepted && tree[i]==Visited && bits==0 && dist==0);
    rec[3*Words]=0x01010101;
    assert(run()==Accepted && tree[i]==(Visited|Quad) && out[0]==0);
    flags[i]=FullValid|ZeroStop;
    assert(run()==Accepted && dist==4 && out[0]==0x01010101);
    for (auto& v:out) v=0xdeadbeef;
    assert(run(8,8,32,8)==RepairRequired);
    for (auto v:out) assert(v==0xdeadbeef);

    // First child ties the parent after one word differs. Later children
    // are absent. All cells must refer to the parent again after rollback.
    flags[0]=FullValid;
    flags[1]=FullValid|EdgeStop;
    rec[0]=0x02000000;
    rec[Words]=0x01010101;
    assert(run(64,64)==Accepted && tree[0]==(Visited|Aborted) && tree[2]==0);
    for (unsigned j=0;j<Words;j++) assert(out[j]==rec[j]);
    // With no early stop, visit all 85 nodes and keep all 64 leaves.
    for (auto& v:flags) v=FullValid|QuadValid;
    for (auto& v:rec) v=0;
    for (auto& v:syntax) v=1u<<15;
    assert(run(64,64)==Accepted && dist==0 && bits==0);
    for (unsigned j=0;j<Nodes;j++) assert(tree[j]==(j<21 ? (Visited|Split) : Visited));
    std::puts("PASS CU search");
}
