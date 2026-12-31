#include "cu_search.h"
#include "CommonLib/RdCost.h"

namespace {
using FixedPointRdCost::calcRdCostFracBitsQ16;

// Chroma rounds per transform block. A 64x64 CU has four chroma TBs
// per plane, whereas an 8x8 NxN trial has only one per plane.
uint64_t measure(const uint32_t orig[1536],const uint32_t recon[7680],
                 unsigned x,unsigned y,unsigned d,unsigned bank,unsigned weight) {
#pragma HLS INLINE off
    uint64_t total=0;
    for (unsigned c=0;c<3;c++) {
        unsigned shift=c!=0;
        unsigned blocks=d==0 ? 4 : 1;
        unsigned n=64u>>((d==0 ? 1 : d)+shift);
        for (unsigned q=0;q<blocks;q++) {
            unsigned ox=(x>>shift)+(q&1)*n;
            unsigned oy=(y>>shift)+(q>>1)*n;
            uint32_t sse=0;
            for (unsigned j=0;j<n;j++) {
                unsigned p=cu::offset(c,ox,oy+j);
                for (unsigned i=0;i<n/4;i++) {
#pragma HLS PIPELINE II=1
                    uint32_t a=orig[p+i],b=recon[bank*cu::Words+p+i];
                    unsigned sum=0;
                    for (int k=0;k<4;k++) {
#pragma HLS UNROLL
                        int delta=int(uint8_t(a>>(8*k)))-int(uint8_t(b>>(8*k)));
                        sum+=delta*delta;
                    }
                    sse+=sum;
                }
            }
            total+=c==0 ? uint64_t(sse) : (uint64_t(sse)*weight+2048)>>12;
        }
    }
    return total;
}

struct Node {
    unsigned x,y,child;
    bool boundary,descend;
    uint8_t decision;
    uint64_t rate,dist,cost,child_rate,child_dist;
};
}

// Inputs contain reconstructed pixels and estimates of syntax rates, never
// precomputed leaf distortion, RD cost, winning tree or traversal order.
int cu_search(unsigned width,unsigned height,int qp,unsigned estimated_bins,unsigned bin_limit,
              const uint32_t orig[1536],const uint32_t recon[7680],
              const uint64_t rates[85],const uint64_t syntax[85],const uint8_t flags[85],
              uint8_t tree[85],uint32_t raster[1536],uint64_t& bits,uint64_t& distortion) {
#pragma HLS INTERFACE ap_memory port=orig storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=recon storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=rates storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=syntax storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=flags storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=tree storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=raster storage_type=ram_1p
    if (!width || !height || width>64 || height>64 || ((width|height)&7) || qp<0 || qp>51)
        return cu::Invalid;
    Node stack[4];
#pragma HLS ARRAY_PARTITION variable=stack complete
    uint8_t owner[64], decisions[85]={};
    unsigned weight=FixedPointRdCost::chromaWeightQ12(qp);
    unsigned d=0;
    bool enter=true,complete=false;
    stack[0].x=stack[0].y=0;
    // At most 85 entries, 84 child probes (including clipped children)
    // and 85 exits. Strict comparison preserves the earlier trial on ties.
    for (int step=0;step<254 && !complete;step++) {
        Node& f=stack[d];
        unsigned x=f.x,y=f.y,n=64u>>d;
        unsigned id=cu::slot(x,y,d);
        if (enter) {
            f.boundary=x+n>width || y+n>height;
            f.child=0;
            f.child_rate=f.child_dist=0;
            f.rate=f.dist=0;
            f.cost=~uint64_t(0);
            f.decision=cu::Visited;
            f.descend=d<3;
            if (!f.boundary) {
                unsigned ctrl=flags[id];
                if (!(ctrl & cu::FullValid)) return cu::Invalid;
                uint64_t r=rates[id];
                f.rate=uint32_t(r);
                f.dist=measure(orig,recon,x,y,d,d,weight);
                bool stop=(ctrl & (cu::EdgeStop|cu::ZeroStop))!=0;
                if (d==3 && !stop) {
                    if (!(ctrl & cu::QuadValid)) return cu::Invalid;
                    uint64_t other=measure(orig,recon,x,y,d,4,weight);
                    if (calcRdCostFracBitsQ16(r>>32,other,qp) <
                        calcRdCostFracBitsQ16(f.rate,f.dist,qp)) {
                        f.rate=r>>32;
                        f.dist=other;
                        f.decision|=cu::Quad;
                    }
                }
                if (d<3) f.rate+=uint32_t(syntax[id]);
                f.cost=calcRdCostFracBitsQ16(f.rate,f.dist,qp);
                f.descend=d<3 && !stop;
            }
            enter=false;
        } else if (f.descend && f.child<4) {
            unsigned q=f.child++;
            unsigned cx=x+(q&1)*(n/2),cy=y+(q>>1)*(n/2);
            if (cx<width && cy<height) {
                d++;
                stack[d].x=cx;
                stack[d].y=cy;
                enter=true;
            }
        } else {
            if (f.descend) {
                if (!f.boundary) f.child_rate+=syntax[id]>>32;
                if (f.boundary || calcRdCostFracBitsQ16(f.child_rate,f.child_dist,qp)<f.cost) {
                    f.decision|=cu::Split;
                    f.rate=f.child_rate;
                    f.dist=f.child_dist;
                }
            }
            decisions[id]=f.decision;
            // Roll back a losing or partially explored subtree by changing
            // the owner of each 8x8 cell, without copying its samples.
            if (!(f.decision & cu::Split)) {
                for (unsigned j=0;j<n/8;j++) for (unsigned i=0;i<n/8;i++) {
#pragma HLS PIPELINE II=1
                    owner[(y/8+j)*8+x/8+i]=(f.decision & cu::Quad) ? 4 : d;
                }
            }
            if (d==0) {
                bits=f.rate;
                distortion=f.dist;
                complete=true;
            } else {
                Node& parent=stack[d-1];
                parent.child_rate+=f.rate;
                parent.child_dist+=f.dist;
                if (!parent.boundary &&
                    calcRdCostFracBitsQ16(parent.child_rate,parent.child_dist,qp)>=parent.cost) {
                    parent.descend=false;
                    parent.decision|=cu::Aborted;
                }
                d--;
            }
        }
    }
    if (!complete) return cu::Invalid;
    for (unsigned i=0;i<cu::Nodes;i++) {
#pragma HLS PIPELINE II=1
        tree[i]=decisions[i];
    }
    // Never publish an unrepaired reconstruction if the bin cap was hit.
    if (estimated_bins>bin_limit) return cu::RepairRequired;
    unsigned dst=0;
    for (unsigned c=0;c<3;c++) {
        unsigned s=c!=0;
        for (unsigned j=0;j<(height>>s);j++) {
            for (unsigned i=0;i<(width>>s);i+=4) {
#pragma HLS PIPELINE II=1
                unsigned b=owner[((j<<s)/8)*8+(i<<s)/8];
                raster[dst++]=recon[b*cu::Words+cu::offset(c,i,j)];
            }
        }
    }
    return cu::Accepted;
}
