#include "parallel.inc"

// The PS supplies QP-specific rates, scan and scanCG from the pinned model.
QpParam::QpParam(Int qp, ChannelType, Int, Int, ChromaFormat)
    : Qp(qp),per(qp/6),rem(qp%6) {}

int parallel_quant(int logSize, int component, int effective, unsigned scanType,
                   unsigned firstCtx, unsigned cbf, bool hide, bool skip,
                   const unsigned scan[1024], const unsigned groups[64],
                   const int prices[512], const int coeff[1024], int levels[1024]) {
    if(logSize<2 || logSize>5 || component<0 || component>2 || effective<0 ||
       effective>51 || scanType>2 || cbf>4 || firstCtx>(component?15u:27u)) return -1;
    unsigned n=1u<<logSize;
    StaticRateTable rt{};
    int pos=0;
    for(auto& row:rt.quantCbpBits) for(auto& x:row) x=prices[pos++];
    for(auto& channel:rt.sigCoeffGroupBits) for(auto& row:channel) for(auto& x:row) x=prices[pos++];
    for(auto& row:rt.sigFlagBits) for(auto& x:row) x=prices[pos++];
    for(auto& size:rt.lastXBits) for(auto& channel:size) for(auto& x:channel) x=prices[pos++];
    for(auto& size:rt.lastYBits) for(auto& channel:size) for(auto& x:channel) x=prices[pos++];
    for(auto& row:rt.greaterOneBits) for(auto& x:row) x=prices[pos++];
    for(auto& row:rt.levelAbsBits) for(auto& x:row) x=prices[pos++];
    TuQuantParams p{};
    p.log2TrSize=logSize; p.compID=ComponentID(component); p.qtCbfCtx=cbf;
    p.useTransformSkip=skip; p.signDataHiding=hide;
    p.codingParameters={scan,groups,COEFF_SCAN_TYPE(scanType),n/4,n/4,firstCtx};
    int sum=0;
    QpParam qp(effective,CHANNEL_TYPE_LUMA,0,0,CHROMA_420);
    quantIntParallelRdoq(p,rt,CCoeffBuf(coeff,n,n,n),CoeffBuf(levels,n,n,n),sum,qp);
    return sum;
}
