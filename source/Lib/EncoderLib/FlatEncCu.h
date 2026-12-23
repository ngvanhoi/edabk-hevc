/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_FLATENCCU_H
#define EDABK_HEVC_ENCODERLIB_FLATENCCU_H

#include "IntraRdoSearch.h"

/// Flat, non-recursive, zero-heap, CABAC-free CTU/CU Intra encoder for --mode=fast (Issue #11/#12/#13/#14).
class FlatEncCu
{
public:
  static constexpr uint32_t kMaxCuDepth        = IntraPreAnalysis::kMaxCuDepth;
  static constexpr uint32_t kMaxLeavesPerCtu   = 64u;
  static constexpr uint32_t kMaxRqtNodesPerCtu = IntraRdoSearch::kMaxRqtNodesPerCtu;

  FlatEncCu(TrQuant&               trQuant,
            const StaticRateTable& rateTable,
            bool                   enableAllZeroEarlyStop = true,
            FastRmdMode            fastRmdMode            = FastRmdMode::Gradient10);

  // The search and CU pools hold references into this instance.
  FlatEncCu(const FlatEncCu&) = delete;
  FlatEncCu& operator=(const FlatEncCu&) = delete;

  void compressCtuStreaming(Picture&                                      pic,
                            UInt                                          ctuRsAddr,
                            const Slice&                                  slice,
                            const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                            const IntraStreamRefs&                        refs);

  CPelBuf lastCtuOrigBuf(ComponentID comp, const Area& clippedLuma) const
  {
    const Area local(0, 0, clippedLuma.width, clippedLuma.height);
    return m_ctuOrig.subPlaneBuf(comp, local);
  }

  CPelBuf lastCtuPreDbfBuf(ComponentID comp, const Area& clippedLuma) const
  {
    const Area local(0, 0, clippedLuma.width, clippedLuma.height);
    return m_bestRec[0]->subPlaneBuf(comp, local);
  }

private:
  using YuvBlock   = IntraRdoSearch::YuvBlock;
  using CoeffBlock = IntraRdoSearch::CoeffBlock;

  struct CuLeaf
  {
    uint32_t                      ctuRsAddr           = 0;
    uint32_t                      sliceStartCtuTsAddr = 0;
    uint32_t                      tileIdx             = 0;
    Area                          lumaArea;
    uint8_t                       cuDepth             = 0;
    PartSize                      partSize            = SIZE_2Nx2N;
    int8_t                        qp                  = 0;
    uint8_t                       chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);
    uint8_t                       numPUs              = 1;
    std::array<PredictionUnit, 4> pus{};
    uint16_t                      rqtStart            = 0;
    uint16_t                      rqtCount            = 0;
  };

  struct CuStackFrame
  {
    Area                                          cuArea;
    bool                                          entered        = false;
    bool                                          isBoundary     = false;
    bool                                          canSplit       = false;
    bool                                          splitAborted   = false;
    bool                                          parentAllZero  = false;
    uint8_t                                       partIdxInParent = 0;
    uint8_t                                       nextChildIdx   = 0;

    uint64_t                                      bestCost       = UINT64_MAX;
    uint64_t                                      bestFracBits   = 0;
    Distortion                                    bestDist       = 0;
    uint16_t                                      bestLeafCount  = 0;
    uint16_t                                      bestRqtCount   = 0;

    uint64_t                                      splitFracBits  = 0;
    Distortion                                    splitDist      = 0;
    uint16_t                                      splitLeafCount = 0;
    uint16_t                                      splitRqtCount  = 0;

    std::array<CuLeaf, kMaxLeavesPerCtu>          bestLeaves{};
    std::array<RQTNode, kMaxRqtNodesPerCtu>       bestRqtPool{};
    std::array<CuLeaf, kMaxLeavesPerCtu>          splitLeaves{};
    std::array<RQTNode, kMaxRqtNodesPerCtu>       splitRqtPool{};
  };

  void checkIntraMode(Picture&      pic,
                      const Slice&  slice,
                      UInt          ctuRsAddr,
                      uint32_t      depth,
                      PartSize      partSize,
                      CuStackFrame& frame,
                      bool&         outAllZero);

  void loadCtuOrigFromOrgFrame(ChromaFormat                                  chromaFmt,
                               const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                               const Area&                                   clippedCtu);

  void compressCtuCore(Picture& pic, UInt ctuRsAddr, const Slice& slice);

  void addSplitFlagFracBits(const Picture& pic,
                              const Slice&   slice,
                              const Area&    cuArea,
                              uint32_t       depth,
                              bool           splitFlag,
                              uint64_t&      totalFracBits);

  void publishLeavesMetadataToPcs(Picture&            pic,
                                  uint32_t            ctuRsAddr,
                                  const Area&         regionArea,
                                  const CuStackFrame& frame);

  void publishFinalCtuToPcs(Picture&            pic,
                            uint32_t            ctuRsAddr,
                            const Area&         ctuArea,
                            const CuStackFrame& rootFrame,
                            const CoeffBlock&   ctuCoeffs);

  const StaticRateTable& m_rateTable;
  bool                   m_enableAllZeroEarlyStop = true;
  FastRmdMode            m_fastRmdMode            = FastRmdMode::Gradient10;

  std::array<CuStackFrame, kMaxCuDepth>   m_stack{};
  YuvBlock                                m_ctuOrig{};
  IntraPreAnalysis                        m_pre;
  IntraPredictionScratch                  m_scratch;
  IntraRdoSearch                          m_rdo;
  std::array<YuvBlock, kMaxCuDepth>       m_recPoolA{};
  std::array<YuvBlock, kMaxCuDepth>       m_recPoolB{};
  std::array<YuvBlock*, kMaxCuDepth>      m_bestRec{};
  std::array<YuvBlock*, kMaxCuDepth>      m_tempRec{};
  std::array<CoeffBlock, kMaxCuDepth>     m_coeffPoolA{};
  std::array<CoeffBlock, kMaxCuDepth>     m_coeffPoolB{};
  std::array<CoeffBlock*, kMaxCuDepth>    m_bestCoeff{};
  std::array<CoeffBlock*, kMaxCuDepth>    m_splitCoeff{};

  CodingUnit m_metaCu{};
  CodingUnit m_publishCu{};
};

#endif // EDABK_HEVC_ENCODERLIB_FLATENCCU_H
