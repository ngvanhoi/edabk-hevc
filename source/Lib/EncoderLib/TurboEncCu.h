/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_TURBOENCCU_H
#define EDABK_HEVC_ENCODERLIB_TURBOENCCU_H

#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/Unit.h"
#include "EncSlice.h"

#include <array>
#include <cstdint>

class Picture;
class RdCost;
class Slice;
class TrQuant;
struct CabacRdState;

/// Flat, non-recursive, zero-heap CTU/CU Intra encoder for --mode=turbo (Issue #11 Stage 1).
class TurboEncCu : public CtuCompressor
{
public:
  static constexpr uint32_t kMaxCuDepth        = 4u;
  static constexpr uint32_t kMaxLeavesPerCtu   = 64u;
  static constexpr uint32_t kMaxRqtNodesPerCtu = 341u;
  static constexpr uint32_t kCtuLumaPels       = MAX_CU_SIZE * MAX_CU_SIZE;
  static constexpr uint32_t kCtuChromaPels     = kCtuLumaPels >> 2;
  static constexpr uint32_t kRefSpan           = 2u * MAX_CU_SIZE + 1u;

  TurboEncCu(TrQuant&      trQuant,
             const RdCost& rdCost,
             bool          enableAllZeroEarlyStop = true);

  void compressCtu(Picture& pic, UInt ctuRsAddr, const Slice& slice, CabacRdState& cabacRd) override;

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

    Double                                        bestCost       = MAX_DOUBLE;
    UInt                                          bestBits       = 0;
    UInt                                          bestBins       = 0;
    Distortion                                    bestDist       = 0;
    uint16_t                                      bestLeafCount  = 0;
    uint16_t                                      bestRqtCount   = 0;

    UInt                                          splitBits      = 0;
    UInt                                          splitBins      = 0;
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
                      CabacRdState& cabacRd,
                      CuStackFrame& frame,
                      bool&         outAllZero);

  void buildDeterministicRqtDepth1(const Area& cuArea, PartSize partSize, UInt tuLog2Max);

  void estIntraPredLuma(Picture&      pic,
                        const Slice&  slice,
                        uint32_t      cuDepth,
                        CabacRdState& cabacRd,
                        Distortion&   outDistY);

  void estIntraPredChroma(Picture&      pic,
                          const Slice&  slice,
                          uint32_t      cuDepth,
                          CabacRdState& cabacRd,
                          Distortion&   outDistC);

  void intraCodingTuBlock(Picture&      pic,
                          const Slice&  slice,
                          ComponentID   compID,
                          const Area&   tuLumaArea,
                          UInt          trDepthForCbfCtx,
                          bool          useTransformSkip,
                          CPelBuf       origBlk,
                          PelBuf        recoBlk,
                          CabacRdState& cabacRd,
                          TCoeff*       coeffOut,
                          bool&         cbfOut,
                          Distortion&   distOut,
                          Int           default0Save1Load2);

  void initIntraPattern(const Picture&    pic,
                        const Slice&      slice,
                        ComponentID       compID,
                        const Area&       tbLumaArea,
                        UInt              ctuRsAddr,
                        Bool              bFilterRefSamples,
                        const CodingUnit& activeCandCU);

  Int selectLumaRoughModesTopK(const Picture& pic,
                               const Slice&   slice,
                               const Area&    puArea,
                               CPelBuf        origPu,
                               Double         sqrtLambda,
                               CabacRdState&  cabacRd,
                               UInt           outModes[FAST_UDI_MAX_RDMODE_NUM],
                               Int            outMpm[NUM_MOST_PROBABLE_MODES]);

  void precomputeCtuEdgeMaps(const Picture& pic, const Area& ctuArea);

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
  bool shouldSkipCuSplitByEdge(const Area& cuArea, const Position& ctuOrig, uint32_t depth, Int qp) const;

  void addSplitFlagCost(const Picture& pic,
                        const Slice&   slice,
                        CabacRdState&  cabacRd,
                        const Area&    cuArea,
                        uint32_t       depth,
                        bool           splitFlag,
                        UInt&          totalBits,
                        UInt&          totalBins);

  void publishLeavesMetadataToPcs(Picture&            pic,
                                  uint32_t            ctuRsAddr,
                                  const Area&         regionArea,
                                  const CuStackFrame& frame);

  void publishFinalCtuToPcs(Picture&            pic,
                            uint32_t            ctuRsAddr,
                            const Area&         ctuArea,
                            const CuStackFrame& rootFrame,
                            const CoeffBlock&   ctuCoeffs,
                            const YuvBlock&     ctuRec);

  TrQuant&      m_trQuant;
  const RdCost& m_rdCost;
  bool          m_enableAllZeroEarlyStop = true;

  std::array<CuStackFrame, kMaxCuDepth>   m_stack{};
  std::array<YuvBlock, kMaxCuDepth>       m_orig{};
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

  CodingUnit m_trialCu{};
  CodingUnit m_puEstCu{};
  CodingUnit m_metaCu{};
  CodingUnit m_publishCu{};
};

#endif // EDABK_HEVC_ENCODERLIB_TURBOENCCU_H
