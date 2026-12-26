/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_FLATENCCU_H
#define EDABK_HEVC_ENCODERLIB_FLATENCCU_H

#include "IntraRdoSearch.h"

/// Flat, non-recursive, zero-heap, CABAC-free CTU/CU Intra encoder for --mode=fast.
class FlatEncCu
{
public:
  static constexpr uint32_t kMaxCuDepth            = IntraPreAnalysis::kMaxCuDepth;
  static constexpr uint32_t kMaxRqtNodesPerCtu     = IntraRdoSearch::kMaxRqtNodesPerCtu;
  // Worst-case CABAC bin budget per CTU:
  // Above full_90f max (11,194) and Class F max (17,246) for 0% SHA256 change on standard video,
  // while capping extreme QP=0..10 white noise well inside 16 KiB/CTU.
  static constexpr uint32_t kMaxBinsPerCtu         = 24576u;
  static constexpr uint32_t kSaoHeaderHeadroomBins = 128u;
  static constexpr uint32_t kMaxIntraBinsPerCtu    = kMaxBinsPerCtu - kSaoHeaderHeadroomBins;

  void setMaxIntraBinsPerCtuForTesting(uint32_t limit)
  {
    m_maxIntraBinsPerCtu = std::min<uint32_t>(limit, kMaxIntraBinsPerCtu);
  }

  FlatEncCu(TrQuant&               trQuant,
            const StaticRateTable& rateTable,
            bool                   enableAllZeroEarlyStop = true,
            FastRmdMode            fastRmdMode            = FastRmdMode::Gradient10,
            FastQuantMode          fastQuantMode          = FastQuantMode::DirectParallelRdoq);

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
    return m_bestRec[0].subPlaneBuf(comp, local);
  }

private:
  using YuvBlock   = IntraRdoSearch::YuvBlock;
  using YuvView    = IntraRdoSearch::YuvView;
  using CoeffView  = IntraRdoSearch::CoeffView;

  // Exact per-depth (64 >> d)^2 sample/metadata capacities across d = 0..3:
  //   Luma pels:   4096 + 1024 + 256 + 64 = 5440 (d=0..2 split: 5376)
  //   Chroma pels: 1024 +  256 +  64 + 16 = 1360 (d=0..2 split: 1344)
  //   CuLeafs:       64 +   16 +   4 +  1 =   85 (d=0..2 split:   84; d=3 never splits)
  //   RQTNodes:     341 +   85 +  21 +  5 =  452 (d=0..2 split:  447; d=3 never splits)
  static constexpr uint32_t kPackedLumaPelsAll     = 5440u;
  static constexpr uint32_t kPackedChromaPelsAll   = 1360u;
  static constexpr uint32_t kPackedLumaPelsSplit   = 5376u;
  static constexpr uint32_t kPackedChromaPelsSplit = 1344u;
  static constexpr uint32_t kPackedBestLeaves      = 85u;
  static constexpr uint32_t kPackedSplitLeaves     = 84u;
  static constexpr uint32_t kPackedBestRqtNodes    = 452u;
  static constexpr uint32_t kPackedSplitRqtNodes   = 447u;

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

    uint64_t splitFracBits  = 0;
    Distortion splitDist    = 0;
    uint16_t splitLeafCount = 0;
    uint16_t splitRqtCount  = 0;

    uint16_t bestLeafCap    = 0;
    uint16_t bestRqtCap     = 0;
    uint16_t splitLeafCap   = 0;
    uint16_t splitRqtCap    = 0;
    CuLeaf*  bestLeaves     = nullptr;
    RQTNode* bestRqtPool    = nullptr;
    CuLeaf*  splitLeaves    = nullptr;
    RQTNode* splitRqtPool   = nullptr;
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
                              UInt           ctuRsAddr,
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
                            CoeffView           ctuCoeffs);

  uint32_t countIntraCtuBinsUpperBound(const Slice&        slice,
                                       ChromaFormat        chromaFmt,
                                       const Position&     ctuOrig,
                                       const CuStackFrame& rootFrame,
                                       CoeffView           ctuCoeffs,
                                       uint32_t&           outHeaderBins) const;

  void enforceCtuBinBudget(Picture&      pic,
                           UInt          ctuRsAddr,
                           const Slice&  slice,
                           CuStackFrame& rootFrame);

  void buildMinimalZeroFallbackCtu(Picture&      pic,
                                   UInt          ctuRsAddr,
                                   const Slice&  slice,
                                   CuStackFrame& rootFrame);

  const StaticRateTable& m_rateTable;
  bool                   m_enableAllZeroEarlyStop = true;
  FastRmdMode            m_fastRmdMode            = FastRmdMode::Gradient10;

  std::array<CuStackFrame, kMaxCuDepth>   m_stack{};
  YuvBlock                                m_ctuOrig{};
  IntraPreAnalysis                        m_pre;
  IntraPredictionScratch                  m_scratch;
  IntraRdoSearch                          m_rdo;

  struct PackedRecStorage
  {
    std::array<Pel, kPackedLumaPelsAll>   y{};
    std::array<Pel, kPackedChromaPelsAll> cb{};
    std::array<Pel, kPackedChromaPelsAll> cr{};
  };
  PackedRecStorage                        m_recStorageA{};
  PackedRecStorage                        m_recStorageB{};
  std::array<YuvView, kMaxCuDepth>        m_bestRec{};
  std::array<YuvView, kMaxCuDepth>        m_tempRec{};

  std::array<TCoeff, kPackedLumaPelsAll>     m_bestCoeffY{};
  std::array<TCoeff, kPackedChromaPelsAll>   m_bestCoeffCb{};
  std::array<TCoeff, kPackedChromaPelsAll>   m_bestCoeffCr{};
  std::array<TCoeff, kPackedLumaPelsSplit>   m_splitCoeffY{};
  std::array<TCoeff, kPackedChromaPelsSplit> m_splitCoeffCb{};
  std::array<TCoeff, kPackedChromaPelsSplit> m_splitCoeffCr{};
  std::array<CoeffView, kMaxCuDepth>         m_bestCoeff{};
  std::array<CoeffView, kMaxCuDepth>         m_splitCoeff{};

  std::array<CuLeaf, kPackedBestLeaves>      m_bestLeavesStorage{};
  std::array<CuLeaf, kPackedSplitLeaves>     m_splitLeavesStorage{};
  std::array<RQTNode, kPackedBestRqtNodes>   m_bestRqtStorage{};
  std::array<RQTNode, kPackedSplitRqtNodes>  m_splitRqtStorage{};

  std::array<TCoeff, MAX_TU_SIZE * MAX_TU_SIZE> m_tier2WorkCoeff{};
  std::array<TCoeff, MAX_TU_SIZE * MAX_TU_SIZE> m_tier2BestCoeff{};

  CodingUnit m_metaCu{};
  CodingUnit m_publishCu{};
  uint32_t   m_maxIntraBinsPerCtu = kMaxIntraBinsPerCtu;
};

#endif // EDABK_HEVC_ENCODERLIB_FLATENCCU_H
