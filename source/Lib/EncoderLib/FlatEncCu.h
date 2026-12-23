/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_FLATENCCU_H
#define EDABK_HEVC_ENCODERLIB_FLATENCCU_H

#include "CommonLib/Buffer.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Unit.h"
#include "EncLib.h"

#include <array>
#include <cstdint>

class Picture;
class Slice;
class TrQuant;

struct IntraStreamRefs
{
  std::array<const Pel*, MAX_NUM_COMPONENT> aboveRow{};
  std::array<const Pel*, MAX_NUM_COMPONENT> leftCol{};
  std::array<Pel, MAX_NUM_COMPONENT>        aboveLeft{};
};

/// Flat, non-recursive, zero-heap, CABAC-free CTU/CU Intra encoder for --mode=fast (Issue #11/#12/#13/#14).
class FlatEncCu
{
public:
  static constexpr uint32_t kMaxCuDepth        = 4u;
  static constexpr uint32_t kMaxLeavesPerCtu   = 64u;
  static constexpr uint32_t kMaxRqtNodesPerCtu = 341u;
  static constexpr uint32_t kCtuLumaPels       = MAX_CU_SIZE * MAX_CU_SIZE;
  static constexpr uint32_t kCtuChromaPels     = kCtuLumaPels >> 2;
  static constexpr uint32_t kRefSpan           = 2u * MAX_CU_SIZE + 1u;
  static constexpr uint32_t kStreamCanvasW_Y   = 1u + 2u * MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasH_Y   = 1u + MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasW_C   = 1u + MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasH_C   = 1u + (MAX_CU_SIZE >> 1);

  FlatEncCu(TrQuant&               trQuant,
            const StaticRateTable& rateTable,
            bool                   enableAllZeroEarlyStop = true,
            FastRmdMode            fastRmdMode            = FastRmdMode::Gradient10);

  static constexpr uint32_t kMaxGradientAngularCandidates = 5u;
  static constexpr uint32_t kMaxGradientRmdCandidates     = 10u;
  static constexpr uint32_t kPreAnalysisAngModes          = kMaxGradientAngularCandidates;
  static constexpr uint32_t kPreAnalysisBaseModes         = 7u;   // Planar(0), DC(1), 5 angular modes
  static constexpr uint32_t kMaxPreAnalysisPus            = 341u; // 1 + 4 + 16 + 64 + 256
  static constexpr uint32_t kMaxEdgePruneCus              = 85u;  // 1 + 4 + 16 + 64 (sizes 64..8)

  struct CtuPreAnalysisCfg
  {
    uint32_t     ctuWidth                = MAX_CU_SIZE;
    uint32_t     ctuHeight               = MAX_CU_SIZE;
    uint32_t     clipW                   = MAX_CU_SIZE;
    uint32_t     clipH                   = MAX_CU_SIZE;
    uint32_t     maxDiff                 = 3u;
    uint32_t     quadtreeTULog2MinSize   = 2u;
    Int          bitDepth                = 8;
    ChromaFormat chromaFormat            = CHROMA_420;
    Int          qp                      = 32;
    bool         intraSmoothingDisabled  = false;
    bool         useStrongIntraSmoothing = true;
  };

  struct CtuPreAnalysisTable
  {
    static constexpr uint8_t kFlagValid       = 1u << 0;
    static constexpr uint8_t kFlagConsumed    = 1u << 1;

    // Core payload: 341 * (7 * 4 + 5) = 11,253 B (10.99 KiB).
    std::array<std::array<uint32_t, kPreAnalysisBaseModes>, kMaxPreAnalysisPus> satd{};
    std::array<std::array<uint8_t, kPreAnalysisAngModes>, kMaxPreAnalysisPus>   angModes{};
    std::array<uint8_t, kMaxPreAnalysisPus>                                             puFlags{};
    std::array<uint8_t, kMaxEdgePruneCus>                                               skipCuSplitByEdge{};

    static constexpr uint32_t puSlotIndex(uint32_t lx, uint32_t ly, uint32_t puSize)
    {
      if (puSize == 64u) return 0u;
      if (puSize == 32u) return 1u + ((ly >> 5u) << 1u) + (lx >> 5u);
      if (puSize == 16u) return 5u + ((ly >> 4u) << 2u) + (lx >> 4u);
      if (puSize == 8u)  return 21u + ((ly >> 3u) << 3u) + (lx >> 3u);
      return 85u + ((ly >> 2u) << 4u) + (lx >> 2u);
    }

    bool isValid(uint32_t slot) const { return (puFlags[slot] & kFlagValid) != 0u; }
  };

  /// Pure integer gradient-guided angular mode selector (0 div, 0 float, 0 heap).
  /// Reads edgeX = I(x-1,y) - I(x+1,y) and edgeY = I(x,y-1) - I(x,y+1) inside localPuArea.
  static Int selectGradientAngularModes(const int16_t* edgeX,
                                        const int16_t* edgeY,
                                        uint32_t       clipW,
                                        uint32_t       clipH,
                                        const Area&    localPuArea,
                                        Int            maxAngular,
                                        UInt           outAng[35]);

  /// Stage 1 IntraPreAnalysis: reads ONLY intra-CTU original luma samples (HW-01.5 compliant).
  /// Takes no Picture, Slice, CodingUnit, or reconstructed reference input.
  void runCtuPreAnalysis(const CtuPreAnalysisCfg& cfg, const Pel* origY, ptrdiff_t origStride);

  const CtuPreAnalysisTable& preAnalysisTable() const { return m_preTable; }

  /// Builds the Gradient10 RMD candidate list with strict MPM-independent angular quota:
  /// Planar(0), DC(1), fixed kMaxGradientAngularCandidates angular modes, then unique valid
  /// mpm[0..2] slots without backfilling overlaps into angular (7 <= count <= 10).
  static Int buildGradientRmdCandidateList(
    const std::array<uint8_t, kPreAnalysisAngModes>& angles,
    const Int mpm[NUM_MOST_PROBABLE_MODES], UInt outModes[kMaxGradientRmdCandidates]);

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
  struct YuvBlock
  {
    std::array<Pel, kCtuLumaPels>   y{};
    std::array<Pel, kCtuChromaPels> cb{};
    std::array<Pel, kCtuChromaPels> cr{};
    uint32_t                        lumaWidth = 0;

    PelBuf planeBuf(ComponentID comp)
    {
      const uint32_t w = (comp == COMPONENT_Y) ? lumaWidth : (lumaWidth >> 1);
      Pel*           p = (comp == COMPONENT_Y) ? y.data() : ((comp == COMPONENT_Cb) ? cb.data() : cr.data());
      return PelBuf(p, static_cast<ptrdiff_t>(w), w, w);
    }

    CPelBuf planeBuf(ComponentID comp) const
    {
      const uint32_t w = (comp == COMPONENT_Y) ? lumaWidth : (lumaWidth >> 1);
      const Pel*     p = (comp == COMPONENT_Y) ? y.data() : ((comp == COMPONENT_Cb) ? cb.data() : cr.data());
      return CPelBuf(p, static_cast<ptrdiff_t>(w), w, w);
    }

    PelBuf subPlaneBuf(ComponentID comp, const Area& lumaSubArea)
    {
      const uint32_t shift = (comp == COMPONENT_Y) ? 0u : 1u;
      return planeBuf(comp).subBuf(static_cast<uint32_t>(lumaSubArea.x) >> shift,
                                   static_cast<uint32_t>(lumaSubArea.y) >> shift,
                                   lumaSubArea.width >> shift,
                                   lumaSubArea.height >> shift);
    }

    CPelBuf subPlaneBuf(ComponentID comp, const Area& lumaSubArea) const
    {
      const uint32_t shift = (comp == COMPONENT_Y) ? 0u : 1u;
      return planeBuf(comp).subBuf(static_cast<uint32_t>(lumaSubArea.x) >> shift,
                                   static_cast<uint32_t>(lumaSubArea.y) >> shift,
                                   lumaSubArea.width >> shift,
                                   lumaSubArea.height >> shift);
    }
  };

  struct CoeffBlock
  {
    std::array<TCoeff, kCtuLumaPels>   y{};
    std::array<TCoeff, kCtuChromaPels> cb{};
    std::array<TCoeff, kCtuChromaPels> cr{};

    TCoeff* data(ComponentID comp)
    {
      return (comp == COMPONENT_Y) ? y.data() : ((comp == COMPONENT_Cb) ? cb.data() : cr.data());
    }

    const TCoeff* data(ComponentID comp) const
    {
      return (comp == COMPONENT_Y) ? y.data() : ((comp == COMPONENT_Cb) ? cb.data() : cr.data());
    }
  };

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

  void buildDeterministicRqtDepth1(const Area& cuArea, PartSize partSize, UInt tuLog2Max);

  void estIntraPredLuma(Picture&     pic,
                        const Slice& slice,
                        uint32_t     cuDepth,
                        Distortion&  outDistY);

  void estIntraPredChroma(Picture&     pic,
                          const Slice& slice,
                          uint32_t     cuDepth,
                          Distortion&  outDistC);

  void intraCodingTuBlock(Picture&     pic,
                          const Slice& slice,
                          ComponentID  compID,
                          const Area&  tuLumaArea,
                          UInt         trDepthForCbfCtx,
                          bool         useTransformSkip,
                          CPelBuf      origBlk,
                          PelBuf       recoBlk,
                          TCoeff*      coeffOut,
                          bool&        cbfOut,
                          Distortion&  distOut,
                          Int          default0Save1Load2);

  void initIntraPattern(const Picture&    pic,
                        const Slice&      slice,
                        ComponentID       compID,
                        const Area&       tbLumaArea,
                        UInt              ctuRsAddr,
                        Bool              bFilterRefSamples,
                        const CodingUnit& activeCandCU);

  void initOrigIntraPattern(uint32_t lx,
                            uint32_t ly,
                            uint32_t puWidth,
                            uint32_t puHeight,
                            uint32_t clipW,
                            uint32_t clipH,
                            Int      bitDepth,
                            bool     useStrongIntraSmoothing);

  Int selectLumaRoughModesTopK(const Picture& pic,
                               const Slice&   slice,
                               const Area&    puArea,
                               CPelBuf        origPu,
                               UInt           outModes[FAST_UDI_MAX_RDMODE_NUM],
                               Int            outMpm[NUM_MOST_PROBABLE_MODES]);

  void precomputeCtuEdgeMaps(const Picture& pic, const Area& ctuArea);
  void computeCtuEdgeMaps(uint32_t clipW, uint32_t clipH);

  void loadCtuOrigFromOrgFrame(ChromaFormat                                  chromaFmt,
                               const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                               const Area&                                   clippedCtu);

  void loadStreamCanvasRefs(const Picture&         pic,
                            const Position&        ctuOrig,
                            const IntraStreamRefs& refs);

  PelBuf  streamCanvasBuf(ComponentID comp);
  CPelBuf streamCanvasBuf(ComponentID comp) const;
  PelBuf  targetRecSubBuf(Picture& pic, ComponentID compID, const Area& frameCompArea);
  CPelBuf targetRecBuf(const Picture& pic, ComponentID compID, Position lumaOrigin, Position& outOrigin) const;

  void compressCtuCore(Picture& pic, UInt ctuRsAddr, const Slice& slice);

  void computeBlockEdgeMetrics(uint32_t lx,
                               uint32_t ly,
                               uint32_t blockSize,
                               uint32_t log2BlockSize,
                               int32_t  outG[4],
                               int32_t  outL[4],
                               int32_t& outSubGMaxH,
                               int32_t& outSubGMaxV,
                               bool     computeSubStrips) const;

  // Global/local multi-directional edge homogeneity check (Min & Cheung, IEEE TCSVT 2015).
  bool shouldSkipCuSplitByEdgeLocal(uint32_t lx, uint32_t ly, uint32_t blockSize, uint32_t depth, Int qp) const;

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

  TrQuant&               m_trQuant;
  const StaticRateTable& m_rateTable;
  bool                   m_enableAllZeroEarlyStop = true;
  FastRmdMode            m_fastRmdMode            = FastRmdMode::Gradient10;

  std::array<CuStackFrame, kMaxCuDepth>   m_stack{};
  YuvBlock                                m_ctuOrig{};
  std::array<YuvBlock, kMaxCuDepth>       m_recPoolA{};
  std::array<YuvBlock, kMaxCuDepth>       m_recPoolB{};
  std::array<YuvBlock*, kMaxCuDepth>      m_bestRec{};
  std::array<YuvBlock*, kMaxCuDepth>      m_tempRec{};
  std::array<CoeffBlock, kMaxCuDepth>     m_coeffPoolA{};
  std::array<CoeffBlock, kMaxCuDepth>     m_coeffPoolB{};
  std::array<CoeffBlock*, kMaxCuDepth>    m_bestCoeff{};
  std::array<CoeffBlock*, kMaxCuDepth>    m_splitCoeff{};

  std::array<Pel, kCtuLumaPels>                       m_ctuOrigY{};
  std::array<std::array<int16_t, kCtuLumaPels>, 4>    m_ctuLocalEdge{};
  CtuPreAnalysisTable                                 m_preTable{};
  uint32_t                                            m_ctuClipW = 0;
  uint32_t                                            m_ctuClipH = 0;

  std::array<Pel, kRefSpan * kRefSpan>                m_unfilteredRef{};
  std::array<Pel, kRefSpan * kRefSpan>                m_filteredRef{};
  std::array<std::array<Pel, kCtuLumaPels>, MAX_NUM_COMPONENT> m_sharedPredTs{};
  std::array<Pel, kCtuLumaPels>                       m_scratchPred{};
  std::array<Pel, kCtuLumaPels>                       m_scratchResi{};
  std::array<Pel, kCtuLumaPels>                       m_scratchReco{};
  std::array<Pel, kCtuLumaPels>                       m_bestTuReco{};
  std::array<TCoeff, kCtuLumaPels>                    m_bestTuCoeff{};

  CoeffBlock                                          m_trialCoeffs{};
  std::array<TCoeff, kCtuLumaPels>                    m_bestPuCoeffY{};
  std::array<Pel, kCtuLumaPels>                       m_bestPuRecoY{};
  std::array<std::array<TCoeff, kCtuChromaPels>, 2>   m_bestChromaCoeff{};
  std::array<std::array<Pel, kCtuChromaPels>, 2>      m_bestChromaReco{};

  std::array<Pel, kStreamCanvasW_Y * kStreamCanvasH_Y> m_ctuRecCanvasY{};
  std::array<Pel, kStreamCanvasW_C * kStreamCanvasH_C> m_ctuRecCanvasCb{};
  std::array<Pel, kStreamCanvasW_C * kStreamCanvasH_C> m_ctuRecCanvasCr{};
  Position                                             m_streamCtuOrig{};

  CodingUnit m_trialCu{};
  CodingUnit m_puEstCu{};
  CodingUnit m_metaCu{};
  CodingUnit m_publishCu{};
};

#endif // EDABK_HEVC_ENCODERLIB_FLATENCCU_H
