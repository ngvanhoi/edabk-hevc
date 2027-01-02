/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_INTRARDOSEARCH_H
#define EDABK_HEVC_ENCODERLIB_INTRARDOSEARCH_H

#include "CommonLib/Buffer.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Unit.h"
#include "EncLib.h"
#include "IntraPreAnalysis.h"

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

// Stage 2 owns trial RQT construction, mode decisions and reconstruction.
class IntraRdoSearch
{
public:
  static constexpr uint32_t kMaxRqtNodesPerCtu = 341u;
  static constexpr uint32_t kCtuLumaPels       = IntraPreAnalysis::kCtuLumaPels;
  static constexpr uint32_t kCtuChromaPels     = kCtuLumaPels >> 2;
  static constexpr uint32_t kMaxTuPels         = static_cast<uint32_t>(MAX_TU_SIZE * MAX_TU_SIZE);
  static constexpr uint32_t kStreamCanvasW_Y   = 1u + 2u * MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasH_Y   = 1u + MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasW_C   = 1u + MAX_CU_SIZE;
  static constexpr uint32_t kStreamCanvasH_C   = 1u + (MAX_CU_SIZE >> 1);
  static constexpr uint32_t kMaxGradientRmdCandidates = 10u;
  using CtuPreAnalysisTable = IntraPreAnalysis::CtuPreAnalysisTable;

  struct YuvView
  {
    Pel*     y         = nullptr;
    Pel*     cb        = nullptr;
    Pel*     cr        = nullptr;
    uint32_t lumaWidth = 0;

    PelBuf planeBuf(ComponentID comp) const
    {
      const uint32_t w = (comp == COMPONENT_Y) ? lumaWidth : (lumaWidth >> 1);
      Pel*           p = (comp == COMPONENT_Y) ? y : ((comp == COMPONENT_Cb) ? cb : cr);
      return PelBuf(p, static_cast<ptrdiff_t>(w), w, w);
    }

    PelBuf subPlaneBuf(ComponentID comp, const Area& lumaSubArea) const
    {
      const uint32_t shift = (comp == COMPONENT_Y) ? 0u : 1u;
      return planeBuf(comp).subBuf(static_cast<uint32_t>(lumaSubArea.x) >> shift,
                                   static_cast<uint32_t>(lumaSubArea.y) >> shift,
                                   lumaSubArea.width >> shift,
                                   lumaSubArea.height >> shift);
    }
  };

  struct CoeffView
  {
    TCoeff* y  = nullptr;
    TCoeff* cb = nullptr;
    TCoeff* cr = nullptr;

    TCoeff* data(ComponentID comp) const
    {
      return (comp == COMPONENT_Y) ? y : ((comp == COMPONENT_Cb) ? cb : cr);
    }
  };

  struct YuvBlock
  {
    std::array<Pel, kCtuLumaPels>   y{};
    std::array<Pel, kCtuChromaPels> cb{};
    std::array<Pel, kCtuChromaPels> cr{};
    uint32_t                        lumaWidth = 0;

    operator YuvView() { return { y.data(), cb.data(), cr.data(), lumaWidth }; }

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

  IntraRdoSearch(TrQuant& trQuant, const StaticRateTable& rateTable, FastRmdMode fastRmdMode,
                 const YuvBlock& ctuOrig, IntraPreAnalysis& pre, IntraPredictionScratch& scratch,
                 FastQuantMode fastQuantMode = FastQuantMode::DirectParallelRdoq);

  void loadStreamCanvasRefs(const Picture&         pic,
                            const Position&        ctuOrig,
                            const IntraStreamRefs& refs);

  PelBuf  targetRecSubBuf(Picture& pic, ComponentID compID, const Area& frameCompArea);

  // Views are valid until the next partition trial.
  struct Trial
  {
    const CodingUnit& cu;
    const CoeffBlock& coeffs;
    Distortion        dist;
    uint32_t          fracBits;
  };

  Trial evaluate(Picture& pic, const Slice& slice, UInt ctuRsAddr, const Area& cuArea,
                 uint32_t depth, PartSize partSize, YuvView rec);

  /// Reconstructs a single TB causally from finalized quantized coefficients (no forward transform / RDOQ).
  /// Writes identical reconstructed samples into both ctuRecView (Stage 2 DBF) and m_ctuRecCanvas (next TU/leaf Intra ref).
  void reconstructTuFromCoeffs(Picture&                  pic,
                               const Slice&              slice,
                               const CodingUnit&         leafCu,
                               const Area&               tuLumaArea,
                               ComponentID               compID,
                               const TransformBlockSlot& slot,
                               const TCoeff*             coeffBuf,
                               YuvView                   ctuRecView,
                               const Position&           ctuOrig);

  /// Builds a deterministic zero-CBF minimal RQT for SIZE_2Nx2N into caller-provided static storage (no heap alloc).
  static uint16_t buildMinimalZeroRqt(const Area& cuArea,
                                      UInt        tuLog2Max,
                                      RQTNode*    outNodes,
                                      uint16_t    maxNodes);

  /// Builds the Gradient10 RMD candidate list with strict MPM-independent angular quota:
  /// Planar(0), DC(1), fixed kMaxGradientAngularCandidates angular modes, then unique valid
  /// mpm[0..2] slots without backfilling overlaps into angular (7 <= count <= 10).
  static Int buildGradientRmdCandidateList(
    const std::array<uint8_t, IntraPreAnalysis::kPreAnalysisAngModes>& angles,
    const Int mpm[NUM_MOST_PROBABLE_MODES], UInt outModes[kMaxGradientRmdCandidates]);

  /// Number of chroma modes evaluated in closed-loop RDO for CU >= 16x16 when EDABK_RMD_RECON_REF is enabled
  /// (DM mode plus the two lowest-SAD non-DM modes).
  static constexpr Int kChromaSadKeepCount = 3;
  static constexpr std::array<UInt, NUM_CHROMA_MODE> kChromaParallelFixed5 = {
    PLANAR_IDX, VER_IDX, HOR_IDX, DC_IDX, 34u
  };
  static Int selectChromaModesFromSad4(const UInt     uiModeList[NUM_CHROMA_MODE],
                                       const uint32_t sad4[4],
                                       Int            keepTotal,
                                       UInt           outModes[NUM_CHROMA_MODE]);
  static Int selectChromaModesFromSad5(UInt           lumaMode,
                                       const uint32_t sad5[NUM_CHROMA_MODE],
                                       Int            keepTotal,
                                       UInt           outModes[NUM_CHROMA_MODE]);

private:
  void buildDeterministicRqtDepth1(const Area& cuArea, PartSize partSize, UInt tuLog2Max);

  void estIntraPredLuma(Picture&     pic,
                        const Slice& slice,
                        YuvView      rec,
                        Distortion&  outDistY);

  void estIntraPredChroma(Picture&     pic,
                          const Slice& slice,
                          YuvView      rec,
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
                          Distortion&       distOut,
                          FixedPointQuantOp quantOp);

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
                               UInt           outModes[FAST_UDI_MAX_RDMODE_NUM],
                               Int            outMpm[NUM_MOST_PROBABLE_MODES]);

  PelBuf  streamCanvasBuf(ComponentID comp);
  CPelBuf streamCanvasBuf(ComponentID comp) const;
  CPelBuf targetRecBuf(const Picture& pic, ComponentID compID, Position lumaOrigin, Position& outOrigin) const;

  TrQuant&               m_trQuant;
  const StaticRateTable& m_rateTable;
  FastRmdMode            m_fastRmdMode;
  FixedPointQuantOp      m_searchQuantOp;
  const YuvBlock&        m_ctuOrig;
  IntraPreAnalysis&      m_pre;
  IntraPredictionScratch& m_scratch;

  // Single-TU scratch buffers (max TU in HEVC is MAX_TU_SIZE = 32 -> 1,024 samples).
  std::array<Pel, kMaxTuPels>                         m_scratchResi{};
  std::array<Pel, kMaxTuPels>                         m_scratchReco{};
  std::array<Pel, kMaxTuPels>                         m_bestTuReco{};
  std::array<TCoeff, kMaxTuPels>                      m_bestTuCoeff{};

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
};

#endif // EDABK_HEVC_ENCODERLIB_INTRARDOSEARCH_H
