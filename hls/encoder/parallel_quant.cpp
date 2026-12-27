#include "parallel.inc"
static_assert(base_greaterOneBits == 276 && base_levelAbsBits == 324 &&
              NUM_ONE_FLAG_CTX == 24 && NUM_ABS_FLAG_CTX == 6, "Check parallel_axis price banks");

// The PS supplies QP-specific rates, scan and scanCG from the pinned model.
QpParam::QpParam(Int qp, ChannelType, Int, Int, ChromaFormat)
    : Qp(qp),per(qp/6),rem(qp%6) {}

int parallel_quant(int logSize, int component, int effective, unsigned scanType,
                   unsigned firstCtx, unsigned cbf, bool hide, bool skip,
                   const unsigned scan[1024], const unsigned groups[64],
                   const int prices[512], const int coeff[1024], int levels[1024],
                   const int gt[48], const int mag[12]) {
#pragma HLS INTERFACE ap_memory port=gt storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=mag storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=prices storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=scan storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=coeff storage_type=ram_1p
#pragma HLS INTERFACE ap_memory port=levels storage_type=ram_1p
    if(logSize<2 || logSize>5 || component<0 || component>2 || effective<0 ||
       effective>51 || scanType>2 || cbf>4 || firstCtx>(component?15u:27u)) return -1;
    unsigned n=1u<<logSize;
    TuQuantParams p{};
    p.log2TrSize=logSize; p.compID=ComponentID(component); p.qtCbfCtx=cbf;
    p.useTransformSkip=skip; p.signDataHiding=hide;
    p.codingParameters={scan,groups,COEFF_SCAN_TYPE(scanType),n/4,n/4,firstCtx};
    int sum=0;
    QpParam qp(effective,CHANNEL_TYPE_LUMA,0,0,CHROMA_420);
    quantIntParallelRdoq(p,gt,mag,prices,CCoeffBuf(coeff,n,n,n),CoeffBuf(levels,n,n,n),sum,qp);
    return sum;
}
