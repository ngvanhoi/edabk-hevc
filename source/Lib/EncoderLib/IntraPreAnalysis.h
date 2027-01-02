/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_INTRAPREANALYSIS_H
#define EDABK_HEVC_ENCODERLIB_INTRAPREANALYSIS_H

#include "CommonLib/Buffer.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/CommonDef.h"

#include <array>
#include <cstdint>

// The two stages run sequentially in the Golden Model and reuse these scratch buffers.
struct IntraPredictionScratch
{
  static constexpr uint32_t kRefSpan = 2u * MAX_CU_SIZE + 1u;
  std::array<Pel, kRefSpan * kRefSpan>       unfilteredRef{};
  std::array<Pel, kRefSpan * kRefSpan>       filteredRef{};
  std::array<Pel, MAX_CU_SIZE * MAX_CU_SIZE> pred{};
};

class IntraPreAnalysis
{
public:
  static constexpr uint32_t kMaxCuDepth        = 4u;
  static constexpr uint32_t kCtuLumaPels       = MAX_CU_SIZE * MAX_CU_SIZE;
  static constexpr uint32_t kMaxGradientAngularCandidates = 5u;
  static constexpr uint32_t kPreAnalysisAngModes          = kMaxGradientAngularCandidates;
  static constexpr uint32_t kPreAnalysisBaseModes         = 7u;   // Planar(0), DC(1), 5 angular modes
  static constexpr uint32_t kMaxPreAnalysisPus            = 341u; // 1 + 4 + 16 + 64 + 256
  static constexpr uint32_t kMaxEdgePruneCus              = 85u;  // 1 + 4 + 16 + 64 (sizes 64..8)
  static constexpr uint32_t kMaxTs4x4Blocks               = 256u; // 16 x 16 grid of 4x4 blocks in 64x64 CTU
  static constexpr int32_t  kTsMaxJumpThresh              = 64;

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

    // Angular modes: 341 * 5 = 1,705 B. With EDABK_RMD_RECON_REF OFF,
    // cached SATD adds 341 * 7 * 4 = 9,548 B (11,253 B total before flags).
#ifndef EDABK_RMD_RECON_REF
    std::array<std::array<uint32_t, kPreAnalysisBaseModes>, kMaxPreAnalysisPus> satd{};
#endif
    std::array<std::array<uint8_t, kPreAnalysisAngModes>, kMaxPreAnalysisPus>   angModes{};
    std::array<uint8_t, kMaxPreAnalysisPus>                                             puFlags{};
    std::array<uint8_t, kMaxEdgePruneCus>                                               skipCuSplitByEdge{};
    std::array<uint8_t, kMaxTs4x4Blocks>                                                allowTs4x4{};
#ifdef EDABK_RMD_RECON_REF
    uint64_t                                                                            skipCu8NxNMask = 0ull;

    static constexpr uint32_t cu8SlotIndex(uint32_t lx, uint32_t ly)
    {
      return ((ly >> 3u) << 3u) | (lx >> 3u);
    }

    bool shouldSkipCu8NxN(uint32_t lx, uint32_t ly) const
    {
      return ((skipCu8NxNMask >> cu8SlotIndex(lx, ly)) & 1ull) != 0ull;
    }
#endif

    static constexpr uint32_t ts4x4SlotIndex(uint32_t lx, uint32_t ly)
    {
      return ((ly >> 2u) << 4u) | (lx >> 2u);
    }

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
  void runCtuPreAnalysis(const CtuPreAnalysisCfg& cfg, const Pel* origY, ptrdiff_t origStride,
                         IntraPredictionScratch& scratch);
  void prepareEdges(const Pel* origY, ptrdiff_t origStride, uint32_t clipW, uint32_t clipH);
  // Global/local multi-directional edge homogeneity check (Min & Cheung, IEEE TCSVT 2015).
  bool shouldSkipCuSplitByEdgeLocal(uint32_t lx, uint32_t ly, uint32_t blockSize, uint32_t depth, Int qp) const;

  const CtuPreAnalysisTable& preAnalysisTable() const { return m_preTable; }
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  void markConsumed(uint32_t slot) { m_preTable.puFlags[slot] |= CtuPreAnalysisTable::kFlagConsumed; }
  void recordUsage() const;
#endif

#ifdef EDABK_RMD_RECON_REF
  bool hasAllowTs4x4InBlock(uint32_t lx, uint32_t ly, uint32_t blockSize) const;
#endif

  // With EDABK_RMD_RECON_REF OFF, late MPMs use the same original luma as the seven base modes.
  void initOrigIntraPattern(uint32_t lx, uint32_t ly, uint32_t puWidth, uint32_t puHeight,
                            Int bitDepth, bool useStrongIntraSmoothing, IntraPredictionScratch& scratch) const;

private:
  void computeCtuEdgeMaps(uint32_t clipW, uint32_t clipH);
  void computeCtuTsFlags(uint32_t clipW, uint32_t clipH);
#ifdef EDABK_RMD_RECON_REF
  struct Cu8GradAniso
  {
    uint32_t maxM4 = 0u;
    uint32_t m8    = 0u;
    uint32_t d8    = 0u;
    uint32_t ah8   = 0u;
    uint32_t ad8   = 0u;
    uint32_t sg8   = 0u;
  };
  Cu8GradAniso computeCu8Aniso(uint32_t lx, uint32_t ly) const;
#endif
  void computeBlockEdgeMetrics(uint32_t lx,
                               uint32_t ly,
                               uint32_t blockSize,
                               uint32_t log2BlockSize,
                               int32_t  outG[4],
                               int32_t  outL[4],
                               int32_t& outSubGMaxH,
                               int32_t& outSubGMaxV,
                               bool     computeSubStrips) const;

  std::array<Pel, kCtuLumaPels>                       m_ctuOrigY{};
  std::array<std::array<int16_t, kCtuLumaPels>, 4>    m_ctuLocalEdge{};
  CtuPreAnalysisTable                                 m_preTable{};
  uint32_t                                            m_ctuClipW = 0;
  uint32_t                                            m_ctuClipH = 0;
};

#endif // EDABK_HEVC_ENCODERLIB_INTRAPREANALYSIS_H
