/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "IntraRdoSearch.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/Quant.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"
#include "CommonLib/Slice.h"
#include "CommonLib/TrQuant.h"
#include "CommonLib/UnitTools.h"
#include "StaticRateEstimator.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

namespace
{

struct PuLeafFlags
{
  bool cbf           = false;
  bool transformSkip = false;
};

struct ChromaNodeFlags
{
  bool cbPresent = false;
  bool cbCbf     = false;
  bool cbTs      = false;
  bool crPresent = false;
  bool crCbf     = false;
  bool crTs      = false;
};

void computeResidual(CPelBuf orig, CPelBuf pred, PelBuf resi, Int bitDepth)
{
  for (UInt y = 0; y < resi.height; ++y)
  {
    const Pel* origRow = orig.row(y);
    const Pel* predRow = pred.row(y);
    Pel*       resiRow = resi.row(y);
    for (UInt x = 0; x < resi.width; ++x)
    {
      if (bitDepth == 8)
      {
        assert(origRow[x] >= 0 && origRow[x] <= 255);
        assert(predRow[x] >= 0 && predRow[x] <= 255);
      }
      const Pel diff = origRow[x] - predRow[x];
      if (bitDepth == 8)
      {
        assert(diff >= -255 && diff <= 255);
      }
      resiRow[x] = diff;
    }
  }
  (void)bitDepth;
}

void zeroTuBlock(CoeffBuf coeffs, PelBuf resi)
{
  for (UInt y = 0; y < coeffs.height; ++y)
  {
    std::memset(coeffs.row(y), 0, sizeof(TCoeff) * coeffs.width);
  }
  for (UInt y = 0; y < resi.height; ++y)
  {
    std::memset(resi.row(y), 0, sizeof(Pel) * resi.width);
  }
}

void reconstructTuBlock(CPelBuf pred, CPelBuf resi, PelBuf reco, PelBuf recPic, Int bitDepth)
{
  for (UInt y = 0; y < reco.height; ++y)
  {
    const Pel* predRow   = pred.row(y);
    const Pel* resiRow   = resi.row(y);
    Pel*       recoRow   = reco.row(y);
    Pel*       recPicRow = recPic.row(y);
    for (UInt x = 0; x < reco.width; ++x)
    {
      const Pel sample = Pel(ClipBD<Int>(Int(predRow[x]) + Int(resiRow[x]), bitDepth));
      if (bitDepth == 8)
      {
        assert(sample >= 0 && sample <= 255);
      }
      recoRow[x]   = sample;
      recPicRow[x] = sample;
    }
  }
}

void assertQuantizedLevelRange(const TCoeff* coeffs, size_t count)
{
  for (size_t i = 0; i < count; ++i)
  {
    assert(coeffs[i] >= -32768 && coeffs[i] <= 32767);
  }
  (void)coeffs;
  (void)count;
}

void updateCandList(UInt mode, uint64_t cost, UInt fastCandNum, UInt* candModeList, uint64_t* candCostList)
{
  UInt shift = 0;
  while (shift < fastCandNum && cost < candCostList[fastCandNum - 1u - shift])
  {
    ++shift;
  }
  if (shift != 0)
  {
    for (UInt i = 1; i < shift; ++i)
    {
      candModeList[fastCandNum - i] = candModeList[fastCandNum - 1u - i];
      candCostList[fastCandNum - i] = candCostList[fastCandNum - 1u - i];
    }
    candModeList[fastCandNum - shift] = mode;
    candCostList[fastCandNum - shift] = cost;
  }
}

Int getRmdCandidateCount(UInt puWidth)
{
  return (puWidth == 8u) ? 3 : 2;
}

void getAllowedChromaDirs(UInt lumaMode, UInt uiModeList[NUM_CHROMA_MODE])
{
  uiModeList[0] = PLANAR_IDX;
  uiModeList[1] = VER_IDX;
  uiModeList[2] = HOR_IDX;
  uiModeList[3] = DC_IDX;
  uiModeList[4] = DM_CHROMA_IDX;
  for (Int i = 0; i < NUM_CHROMA_MODE - 1; ++i)
  {
    if (lumaMode == uiModeList[i])
    {
      uiModeList[i] = 34;
      break;
    }
  }
}

void copyCuMetadataWithoutRqt(const CodingUnit& src, CodingUnit& dst)
{
  dst.cuId                = src.cuId;
  dst.ctuRsAddr           = src.ctuRsAddr;
  dst.sliceStartCtuTsAddr = src.sliceStartCtuTsAddr;
  dst.tileIdx             = src.tileIdx;
  dst.lumaArea            = src.lumaArea;
  dst.cuDepth             = src.cuDepth;
  dst.partSize            = src.partSize;
  dst.qp                  = src.qp;
  dst.chromaIntraMode     = src.chromaIntraMode;
  dst.numPUs              = src.numPUs;
  dst.pus                 = src.pus;
}

} // namespace

namespace
{

FixedPointQuantOp searchQuantOpFor(FastQuantMode mode)
{
  return (mode == FastQuantMode::DirectParallelRdoq) ? FixedPointQuantOp::ParallelRdoq
                                                     : FixedPointQuantOp::Rdoq;
}

} // namespace

IntraRdoSearch::IntraRdoSearch(TrQuant& trQuant, const StaticRateTable& rateTable, FastRmdMode fastRmdMode,
                               const YuvBlock& ctuOrig, IntraPreAnalysis& pre, IntraPredictionScratch& scratch,
                               FastQuantMode fastQuantMode)
  : m_trQuant(trQuant)
  , m_rateTable(rateTable)
  , m_fastRmdMode(fastRmdMode)
  , m_searchQuantOp(searchQuantOpFor(fastQuantMode))
  , m_ctuOrig(ctuOrig)
  , m_pre(pre)
  , m_scratch(scratch)
{
  m_trialCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
  m_puEstCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
}

PelBuf IntraRdoSearch::streamCanvasBuf(ComponentID comp)
{
  if (comp == COMPONENT_Y)
  {
    return PelBuf(m_ctuRecCanvasY.data(), static_cast<ptrdiff_t>(kStreamCanvasW_Y), kStreamCanvasW_Y, kStreamCanvasH_Y);
  }
  Pel* p = (comp == COMPONENT_Cb) ? m_ctuRecCanvasCb.data() : m_ctuRecCanvasCr.data();
  return PelBuf(p, static_cast<ptrdiff_t>(kStreamCanvasW_C), kStreamCanvasW_C, kStreamCanvasH_C);
}

CPelBuf IntraRdoSearch::streamCanvasBuf(ComponentID comp) const
{
  if (comp == COMPONENT_Y)
  {
    return CPelBuf(m_ctuRecCanvasY.data(), static_cast<ptrdiff_t>(kStreamCanvasW_Y), kStreamCanvasW_Y, kStreamCanvasH_Y);
  }
  const Pel* p = (comp == COMPONENT_Cb) ? m_ctuRecCanvasCb.data() : m_ctuRecCanvasCr.data();
  return CPelBuf(p, static_cast<ptrdiff_t>(kStreamCanvasW_C), kStreamCanvasW_C, kStreamCanvasH_C);
}

void IntraRdoSearch::loadStreamCanvasRefs(const Picture&         pic,
                                          const Position&        ctuOrig,
                                          const IntraStreamRefs& refs)
{
  m_streamCtuOrig = ctuOrig;
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        compW    = pic.slice(0).sps.ctuWidth >> csx;
    const UInt        compH    = pic.slice(0).sps.ctuHeight >> csy;
    const UInt        picCompW = static_cast<UInt>(pic.picWidth) >> csx;
    const UInt        picCompH = static_cast<UInt>(pic.picHeight) >> csy;
    const UInt        cx0      = static_cast<UInt>(ctuOrig.x) >> csx;
    const UInt        cy0      = static_cast<UInt>(ctuOrig.y) >> csy;

    PelBuf canvas = streamCanvasBuf(comp);
    std::memset(canvas.row(0), 0, static_cast<size_t>(canvas.width) * sizeof(Pel));
    for (UInt y = 1; y < canvas.height; ++y)
    {
      canvas.at(0, y) = 0;
    }

    if (refs.aboveRow[c] != nullptr && cy0 > 0u)
    {
      canvas.at(0, 0) = (cx0 > 0u) ? refs.aboveLeft[c] : Pel(0);
      const UInt availX = std::min<UInt>(2u * compW, picCompW - cx0);
      std::memcpy(canvas.row(0) + 1, refs.aboveRow[c] + cx0, static_cast<size_t>(availX) * sizeof(Pel));
    }

    if (refs.leftCol[c] != nullptr && cx0 > 0u)
    {
      const UInt availY = std::min<UInt>(compH, picCompH - cy0);
      for (UInt ly = 0; ly < availY; ++ly)
      {
        canvas.at(0, ly + 1u) = refs.leftCol[c][ly];
      }
    }
  }
}

PelBuf IntraRdoSearch::targetRecSubBuf(Picture& pic, ComponentID compID, const Area& frameCompArea)
{
  const UInt csx = getComponentScaleX(compID, pic.chromaFormat);
  const UInt csy = getComponentScaleY(compID, pic.chromaFormat);
  return streamCanvasBuf(compID).subBuf(
    static_cast<uint32_t>(frameCompArea.x - (m_streamCtuOrig.x >> csx) + 1),
    static_cast<uint32_t>(frameCompArea.y - (m_streamCtuOrig.y >> csy) + 1),
    frameCompArea.width,
    frameCompArea.height);
}

CPelBuf IntraRdoSearch::targetRecBuf(const Picture& pic, ComponentID compID, Position compOrigin, Position& outOrigin) const
{
  const UInt csx = getComponentScaleX(compID, pic.chromaFormat);
  const UInt csy = getComponentScaleY(compID, pic.chromaFormat);
  outOrigin      = Position(compOrigin.x - (m_streamCtuOrig.x >> csx) + 1,
                            compOrigin.y - (m_streamCtuOrig.y >> csy) + 1);
  return streamCanvasBuf(compID);
}

void IntraRdoSearch::initIntraPattern(const Picture&    pic,
                                       const Slice&      slice,
                                       ComponentID       compID,
                                       const Area&       tbLumaArea,
                                       UInt              ctuRsAddr,
                                       Bool              bFilterRefSamples,
                                       const CodingUnit& activeCandCU)
{
  const ChannelType chType     = toChannelType(compID);
  const UInt        scaleX     = getComponentScaleX(compID, pic.chromaFormat);
  const UInt        scaleY     = getComponentScaleY(compID, pic.chromaFormat);
  const UInt        compWidth  = tbLumaArea.width >> scaleX;
  const UInt        compHeight = tbLumaArea.height >> scaleY;

  Bool bNeighborFlags[4 * MAX_NUM_PART_IDXS_IN_CTU_WIDTH + 1] = {};
  Int  numAvail                                              = 0;
  buildIntraRefAvailabilityFlags(pic.pcs, tbLumaArea, ctuRsAddr, slice.sliceCurStartCtuTsAddr,
                                 pic.tileIdxMap[ctuRsAddr], bNeighborFlags, numAvail, &activeCandCU);

  constexpr Int iBaseUnitSize = 4;
  const Int     iUnitWidth    = iBaseUnitSize >> scaleX;
  const Int     iUnitHeight   = iBaseUnitSize >> scaleY;
  const UInt    uiROIWidth    = (compWidth << 1) + 1;
  const UInt    uiROIHeight   = (compHeight << 1) + 1;
  const Int     bitDepthChan  = slice.sps.bitDepths.recon[chType];

  Position       origin;
  const CPelBuf  reconstructed = targetRecBuf(pic, compID, Position(tbLumaArea.x >> scaleX, tbLumaArea.y >> scaleY), origin);
  PelBuf         reference(m_scratch.unfilteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);

  prepareIntraReferences(reconstructed, origin, { UInt(iUnitWidth), UInt(iUnitHeight) },
                         bNeighborFlags, bitDepthChan, 0, reference);

  if (bFilterRefSamples)
  {
    PelBuf filtered(m_scratch.filteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);
    filterIntraReferences(reference, filtered, bitDepthChan,
                          isLuma(chType) && slice.sps.useStrongIntraSmoothing);
  }
}

Int IntraRdoSearch::buildGradientRmdCandidateList(
  const std::array<uint8_t, IntraPreAnalysis::kPreAnalysisAngModes>& angles,
  const Int mpm[NUM_MOST_PROBABLE_MODES], UInt outModes[kMaxGradientRmdCandidates])
{
  bool used[35]{};
  Int  count     = 0;
  auto tryAppend = [&](UInt uiMode)
  {
    if (uiMode < 35u && !used[uiMode] && count < static_cast<Int>(kMaxGradientRmdCandidates))
    {
      used[uiMode]      = true;
      outModes[count++] = uiMode;
    }
  };

  tryAppend(PLANAR_IDX);
  tryAppend(DC_IDX);
  for (uint8_t mode : angles)
  {
    tryAppend(mode);
  }
  for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
  {
    if (mpm[i] >= 0 && mpm[i] < 35)
    {
      tryAppend(static_cast<UInt>(mpm[i]));
    }
  }
  return count;
}

Int IntraRdoSearch::selectChromaModesFromSad4(const UInt     uiModeList[NUM_CHROMA_MODE],
                                              const uint32_t sad4[4],
                                              Int            keepTotal,
                                              UInt           outModes[NUM_CHROMA_MODE])
{
  if (keepTotal >= NUM_CHROMA_MODE)
  {
    for (Int i = 0; i < NUM_CHROMA_MODE; ++i)
    {
      outModes[i] = uiModeList[i];
    }
    return NUM_CHROMA_MODE;
  }

  Int keepNonDm = keepTotal - 1;
  if (keepNonDm < 1)
  {
    keepNonDm = 1;
  }
  else if (keepNonDm > 4)
  {
    keepNonDm = 4;
  }

  bool picked[4] = { false, false, false, false };
  for (Int k = 0; k < keepNonDm; ++k)
  {
    Int      bestSlot = -1;
    uint32_t bestSad  = UINT32_MAX;
    for (Int m = 0; m < 4; ++m)
    {
      if (!picked[m] && (bestSlot < 0 || sad4[m] < bestSad))
      {
        bestSlot = m;
        bestSad  = sad4[m];
      }
    }
    picked[bestSlot] = true;
  }

  Int outCnt = 0;
  for (Int m = 0; m < 4; ++m)
  {
    if (picked[m])
    {
      outModes[outCnt++] = uiModeList[m];
    }
  }
  outModes[outCnt++] = DM_CHROMA_IDX;
  return outCnt;
}

Int IntraRdoSearch::selectChromaModesFromSad5(UInt           lumaMode,
                                              const uint32_t sad5[NUM_CHROMA_MODE],
                                              Int            keepTotal,
                                              UInt           outModes[NUM_CHROMA_MODE])
{
  UInt uiModeList[NUM_CHROMA_MODE]{};
  getAllowedChromaDirs(lumaMode, uiModeList);
  const uint32_t sadFrom5[4] = {
    (lumaMode == PLANAR_IDX) ? sad5[4] : sad5[0],
    (lumaMode == VER_IDX)    ? sad5[4] : sad5[1],
    (lumaMode == HOR_IDX)    ? sad5[4] : sad5[2],
    (lumaMode == DC_IDX)     ? sad5[4] : sad5[3],
  };
  return selectChromaModesFromSad4(uiModeList, sadFrom5, keepTotal, outModes);
}

Int IntraRdoSearch::selectLumaRoughModesTopK(const Picture& pic,
                                              const Slice&   slice,
                                              const Area&    puArea,
                                              CPelBuf        origPu,
                                              UInt           outModes[FAST_UDI_MAX_RDMODE_NUM],
                                              Int            outMpm[NUM_MOST_PROBABLE_MODES])
{
  const Int k = getRmdCandidateCount(puArea.width);

  uint64_t candCostList[FAST_UDI_MAX_RDMODE_NUM];
  for (Int i = 0; i < k; ++i)
  {
    outModes[i]     = 0;
    candCostList[i] = FixedPointRdCost::kMaxCost;
  }

  std::array<int32_t, 3> mpm{};
  deriveIntraLumaMPM(pic.pcs, puArea.pos(), m_trialCu.sliceStartCtuTsAddr, m_trialCu.tileIdx,
                     &m_trialCu, mpm);
  for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
  {
    outMpm[i] = mpm[i];
  }

  const Int bitDepth = slice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
  PelBuf    predBuf(m_scratch.pred.data(), puArea.width, puArea.size());

  if (m_fastRmdMode == FastRmdMode::Full35)
  {
    EDABK_BENCH_INC_RMD();
    initIntraPattern(pic, slice, COMPONENT_Y, puArea, m_trialCu.ctuRsAddr, true, m_trialCu);
    const UInt    roiWidth  = (puArea.width << 1) + 1;
    const UInt    roiHeight = (puArea.height << 1) + 1;
    const CPelBuf unfilteredBuf(m_scratch.unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(m_scratch.filteredRef.data(), roiWidth, roiWidth, roiHeight);
    for (Int modeIdx = 0; modeIdx < 35; ++modeIdx)
    {
      const UInt uiMode     = UInt(modeIdx);
      const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puArea.width, puArea.height,
                                                          pic.chromaFormat, slice.sps.intraSmoothingDisabled);
      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, bitDepth, true);
      EDABK_BENCH_ADD_SATD_SAMPLES(puArea.width, puArea.height);
      const Distortion uiSad        = RdCost::calcHad(bitDepth, origPu, predBuf);
      const uint32_t   modeFracBits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, uiMode, outMpm);
      const uint64_t   cost         = FixedPointRdCost::calcRmdCostFracBitsQ12(uiSad, modeFracBits, slice.sliceQp);
      updateCandList(uiMode, cost, UInt(k), outModes, candCostList);
    }
    EDABK_BENCH_ADD_RMD_CANDIDATES(35u);
    return k;
  }

  // Stage 2 is the first point at which the real MPM list affects the ranking.
  const uint32_t lx   = static_cast<uint32_t>(puArea.x - m_streamCtuOrig.x);
  const uint32_t ly   = static_cast<uint32_t>(puArea.y - m_streamCtuOrig.y);
  const uint32_t slot = CtuPreAnalysisTable::puSlotIndex(lx, ly, puArea.width);
  const auto& table = m_pre.preAnalysisTable();
  assert(table.isValid(slot));
  UInt modes[kMaxGradientRmdCandidates]{};
  const Int count = buildGradientRmdCandidateList(table.angModes[slot], outMpm, modes);
  [[maybe_unused]] constexpr Int baseCount = static_cast<Int>(IntraPreAnalysis::kPreAnalysisBaseModes);
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  m_pre.markConsumed(slot);
  const auto end = modes + baseCount;
  EDABK_BENCH_RECORD_STAGE2_MPM0(std::find(modes, end, static_cast<UInt>(outMpm[0])) != end);
#endif
  auto rankMode = [&](UInt mode, Distortion had)
  {
    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);
    const uint64_t cost = FixedPointRdCost::calcRmdCostFracBitsQ12(had, bits, slice.sliceQp);
    updateCandList(mode, cost, UInt(k), outModes, candCostList);
  };
#ifdef EDABK_RMD_RECON_REF
  // Rank each unique candidate once, after its reconstructed neighbours are available.
  EDABK_BENCH_INC_RMD();
  EDABK_BENCH_ADD_RMD_CANDIDATES(static_cast<uint32_t>(count));
  const bool needFilter = !slice.sps.intraSmoothingDisabled && puArea.width >= 8u && puArea.width <= 32u;
  initIntraPattern(pic, slice, COMPONENT_Y, puArea, m_trialCu.ctuRsAddr, needFilter, m_trialCu);
  const UInt side = (puArea.width << 1u) + 1u;
  for (Int i = 0; i < count; ++i)
  {
    const UInt mode = modes[i];
    const Bool filter = shouldFilterIntraReferences(COMPONENT_Y, mode, puArea.width, puArea.height,
                                                   pic.chromaFormat, slice.sps.intraSmoothingDisabled);
    const CPelBuf ref(filter ? m_scratch.filteredRef.data() : m_scratch.unfilteredRef.data(), side, side, side);
    predictIntra(ref, predBuf, mode, CHANNEL_TYPE_LUMA, bitDepth, true);
    EDABK_BENCH_ADD_LATE_SATD_SAMPLES(puArea.width, puArea.height);
    rankMode(mode, RdCost::calcHad(bitDepth, origPu, predBuf));
  }
#else
  for (Int i = 0; i < baseCount; ++i)
  {
    rankMode(modes[i], table.satd[slot][i]);
  }

  // Only missing MPMs require another prediction, using the same original reference.
  if (count > baseCount)
  {
    m_pre.initOrigIntraPattern(lx, ly, puArea.width, puArea.height, bitDepth, slice.sps.useStrongIntraSmoothing, m_scratch);
    const UInt    roiWidth  = (puArea.width << 1u) + 1u;
    const UInt    roiHeight = (puArea.height << 1u) + 1u;
    const CPelBuf unfilteredBuf(m_scratch.unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(m_scratch.filteredRef.data(), roiWidth, roiWidth, roiHeight);
    for (Int i = baseCount; i < count; ++i)
    {
      const UInt uiMode     = modes[i];
      const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puArea.width, puArea.height,
                                                          pic.chromaFormat, slice.sps.intraSmoothingDisabled);
      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, bitDepth, true);
      EDABK_BENCH_ADD_LATE_SATD_SAMPLES(puArea.width, puArea.height);
      rankMode(uiMode, RdCost::calcHad(bitDepth, origPu, predBuf));
    }
    EDABK_BENCH_ADD_RMD_CANDIDATES(static_cast<uint32_t>(count - baseCount));
#ifdef EDABK_ENABLE_BENCH_COUNTERS
    const uint64_t totalPuCands = static_cast<uint64_t>(count);
    if (totalPuCands > BenchCounters::instance().maxRmdCandidatesPerPu)
    {
      BenchCounters::instance().maxRmdCandidatesPerPu = totalPuCands;
    }
#endif
  }

#endif
#ifdef EDABK_RMD_RECON_REF
  Int keptK = k;
  const UInt m1 = outModes[0];
  const bool inMpm1 = (outMpm[0] >= 0 && m1 == static_cast<UInt>(outMpm[0])) ||
                      (outMpm[1] >= 0 && m1 == static_cast<UInt>(outMpm[1])) ||
                      (outMpm[2] >= 0 && m1 == static_cast<UInt>(outMpm[2]));
  const bool agree1 = inMpm1 || (m1 == static_cast<UInt>(table.angModes[slot][0]));
  if (agree1 && !m_pre.hasAllowTs4x4InBlock(lx, ly, puArea.width))
  {
    const uint64_t j1 = candCostList[0];
    // 2->1 when (J2 - J1) / J1 >= 3/8; 3->2 for 8x8 when (J3 - J1) / J1 >= 1/4.
    if (k >= 2 && candCostList[1] >= j1 && (((candCostList[1] - j1) << 3u) >= ((j1 << 1u) + j1)))
    {
      keptK = 1;
    }
    else if (puArea.width == 8u && k == 3 && candCostList[2] >= j1 && (((candCostList[2] - j1) << 2u) >= j1))
    {
      keptK = 2;
    }
  }
  return keptK;
#else
  return k;
#endif
}

void IntraRdoSearch::intraCodingTuBlock(Picture&     pic,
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
                                         FixedPointQuantOp quantOp)
{
  const Bool        bIsLuma    = isLuma(compID);
  const ChannelType chType     = toChannelType(compID);
  const Int         bitDepth   = slice.sps.bitDepths.recon[chType];
  const Size        tuSize(origBlk.width, origBlk.height);
  const UInt        log2TrSize = static_cast<UInt>(g_aucConvertToBit[tuSize.width]) + 2u;
  const UInt        chMode     = bIsLuma ? m_trialCu.puAtLuma(tuLumaArea.pos()).lumaIntraMode
                                         : m_trialCu.resolvedChromaDir();

  assert(tuSize.area() <= kMaxTuPels);
  PelBuf predBuf(m_scratch.pred.data(), tuSize.width, tuSize);
  PelBuf resiBuf(m_scratchResi.data(), tuSize.width, tuSize);

  const Bool bUseFiltered = shouldFilterIntraReferences(
    compID, chMode, tuSize.width, tuSize.height, pic.chromaFormat, slice.sps.intraSmoothingDisabled);
  initIntraPattern(pic, slice, compID, tuLumaArea, m_trialCu.ctuRsAddr, bUseFiltered, m_trialCu);

  const UInt    roiWidth  = (tuSize.width << 1) + 1;
  const UInt    roiHeight = (tuSize.height << 1) + 1;
  const CPelBuf refBuf((bUseFiltered ? m_scratch.filteredRef : m_scratch.unfilteredRef).data(), roiWidth, roiWidth, roiHeight);
  predictIntra(refBuf, predBuf, chMode, chType, bitDepth, true);

  computeResidual(origBlk, predBuf, resiBuf, bitDepth);

  const QpParam cQP(m_trialCu.qp,
                    chType,
                    slice.sps.qpBDOffset[chType],
                    isChroma(compID) ? slice.pps.chromaQpOffset[compID] : 0,
                    pic.chromaFormat);

  TuQuantParams quantParams;
  quantParams.compID                   = compID;
  quantParams.log2TrSize               = log2TrSize;
  quantParams.scalingListType          = getScalingListType(MODE_INTRA, compID);
  quantParams.channelBitDepth          = bitDepth;
  quantParams.maxLog2TrDynamicRange    = slice.sps.maxLog2TrDynamicRange[chType];
  quantParams.isIntraSlice             = slice.isIntra();
  quantParams.isIntraCu                = true;
  quantParams.useTransformSkip         = useTransformSkip;
  quantParams.useDst                   = bIsLuma;
  quantParams.isTransquantBypass       = false;
  quantParams.rotateResidual           = slice.sps.transformSkipRotation && (tuSize.width == 4 && tuSize.height == 4);
  quantParams.extendedPrecision        = slice.sps.extendedPrecision;
  quantParams.signDataHiding           = slice.pps.signDataHidingEnabled;
  quantParams.persistentRiceAdaptation = slice.sps.persistentRiceAdaptation;
  quantParams.golombRiceStatsIdx       = (isChroma(compID) ? 2u : 0u) + (useTransformSkip ? 1u : 0u);
  quantParams.useRootCbfCtx            = false;
  quantParams.qtCbfCtx                 = isChroma(compID) ? trDepthForCbfCtx : (trDepthForCbfCtx == 0u ? 1u : 0u);
  getTUEntropyCodingParameters(quantParams.codingParameters, tuSize.width, tuSize.height, compID,
                               deriveIntraScanType(tuSize.width, compID, Int(chMode)),
                               slice.sps.transformSkipContext && useTransformSkip);

  TCoeff         uiAbsSum = 0;
  const CoeffBuf coefficients(coeffOut, tuSize.width, tuSize);
  assert(!m_trQuant.useRDOQ() && !m_trQuant.useRDOQTS());
  m_trQuant.forwardBlockFixedPoint(quantParams, m_rateTable, resiBuf, coefficients, uiAbsSum, cQP, quantOp);
  assertQuantizedLevelRange(coeffOut, tuSize.area());
  cbfOut = (uiAbsSum > 0);

  if (uiAbsSum > 0)
  {
    m_trQuant.inverseBlock(quantParams, resiBuf, coefficients, cQP);
  }
  else
  {
    zeroTuBlock(coefficients, resiBuf);
  }

  PelBuf recPicBuf = targetRecSubBuf(pic, compID, lumaToComponent420(tuLumaArea, compID));
  reconstructTuBlock(predBuf, resiBuf, recoBlk, recPicBuf, bitDepth);

  const Int qpOff = isChroma(compID) ? slice.pps.chromaQpOffset[compID] : 0;
  distOut += FixedPointRdCost::calcWeightedSse(bitDepth, recoBlk, origBlk, compID, m_trialCu.qp, qpOff, pic.chromaFormat);
}

void IntraRdoSearch::buildDeterministicRqtDepth1(const Area& cuArea, PartSize partSize, UInt tuLog2Max)
{
  auto& nodes = m_trialCu.rqt.nodes;
  nodes.clear();

  RQTNode root;
  root.lumaArea  = cuArea;
  root.parentIdx = -1;
  root.trDepth   = 0;
  nodes.push_back(root);

  for (size_t idx = 0; idx < nodes.size(); ++idx)
  {
    const Area    nodeArea   = nodes[idx].lumaArea;
    const uint8_t trDepth    = nodes[idx].trDepth;
    const UInt    log2TrSize = static_cast<UInt>(g_aucConvertToBit[nodeArea.width]) + 2u;
    const bool    forcedSplit = (partSize == SIZE_NxN && trDepth == 0u) || (log2TrSize > tuLog2Max);

    nodes[idx].isSplit       = forcedSplit;
    nodes[idx].splitSignaled = false;

    if (forcedSplit)
    {
      const uint32_t hw = nodeArea.width >> 1;
      const uint32_t hh = nodeArea.height >> 1;
      for (uint32_t q = 0; q < 4u; ++q)
      {
        const int16_t childIdx = static_cast<int16_t>(nodes.size());
        nodes[idx].childIdx[q] = childIdx;

        RQTNode child;
        child.lumaArea  = Area(nodeArea.x + static_cast<Int>((q & 1u) * hw),
                               nodeArea.y + static_cast<Int>((q >> 1u) * hh),
                               hw,
                               hh);
        child.parentIdx = static_cast<int16_t>(idx);
        child.trDepth   = static_cast<uint8_t>(trDepth + 1u);
        nodes.push_back(child);
      }
    }
    else
    {
      const uint32_t      relX = static_cast<uint32_t>(nodeArea.x - cuArea.x);
      const uint32_t      relY = static_cast<uint32_t>(nodeArea.y - cuArea.y);
      TransformBlockSlot& slot = nodes[idx].tb[COMPONENT_Y];
      slot.present             = true;
      slot.cbf                 = false;
      slot.transformSkip       = false;
      slot.tbSize              = nodeArea.size();
      slot.coeffOffset         = zOrderInCtu4x4(relX, relY) * 16u;
    }
  }

  for (RQTNode& node : nodes)
  {
    if ((!node.isSplit && node.lumaArea.width >= 8u) || (node.isSplit && node.lumaArea.width == 8u))
    {
      const uint32_t relX    = static_cast<uint32_t>(node.lumaArea.x - cuArea.x);
      const uint32_t relY    = static_cast<uint32_t>(node.lumaArea.y - cuArea.y);
      const uint32_t offsetC = zOrderInCtu4x4(relX, relY) * 4u;
      const Size     tbSize  = lumaToChroma420(node.lumaArea.size());
      for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
      {
        TransformBlockSlot& slot = node.tb[comp];
        slot.present             = true;
        slot.cbf                 = false;
        slot.transformSkip       = false;
        slot.tbSize              = tbSize;
        slot.coeffOffset         = offsetC;
      }
    }
  }
}

void IntraRdoSearch::estIntraPredLuma(Picture&     pic,
                                       const Slice& slice,
                                       YuvView      rec,
                                       Distortion&  outDistY)
{
  const UInt numPUs     = m_trialCu.numPUs;
  Distortion totalDistY = 0;

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  std::array<PuLeafFlags, kMaxRqtNodesPerCtu> bestLeafFlags{};

  for (UInt puIdx = 0; puIdx < numPUs; ++puIdx)
  {
    const Area& puArea = m_trialCu.pus[puIdx].lumaArea;
    const Area  relPuArea(puArea.x - m_trialCu.lumaArea.x,
                          puArea.y - m_trialCu.lumaArea.y,
                          puArea.width,
                          puArea.height);
    const Size    puSize        = puArea.size();
    const UInt    puCoeffOffset = zOrderInCtu4x4(static_cast<UInt>(relPuArea.x), static_cast<UInt>(relPuArea.y)) * 16u;
    const Area    ctuOrigPuArea(puArea.x - m_streamCtuOrig.x,
                                puArea.y - m_streamCtuOrig.y,
                                puArea.width,
                                puArea.height);
    const CPelBuf origPu        = m_ctuOrig.subPlaneBuf(COMPONENT_Y, ctuOrigPuArea);

    Int  lumaPred[NUM_MOST_PROBABLE_MODES] = { -1, -1, -1 };
    UInt rdModeList[FAST_UDI_MAX_RDMODE_NUM]{};
    const Int numModes = selectLumaRoughModesTopK(pic, slice, puArea, origPu, rdModeList, lumaPred);

    std::array<uint16_t, kMaxRqtNodesPerCtu> puLeaves{};
    uint16_t                                 numPuLeaves = 0;
    if (m_trialCu.partSize == SIZE_NxN)
    {
      for (size_t i = 1; i < m_trialCu.rqt.nodes.size(); ++i)
      {
        const RQTNode& n = m_trialCu.rqt.nodes[i];
        if (n.tb[COMPONENT_Y].present && puArea.contains(n.lumaArea.pos()))
        {
          puLeaves[numPuLeaves++] = static_cast<uint16_t>(i);
        }
      }
      assert(numPuLeaves > 0u);
    }
    else
    {
      for (size_t i = 0; i < m_trialCu.rqt.nodes.size(); ++i)
      {
        if (m_trialCu.rqt.nodes[i].tb[COMPONENT_Y].present)
        {
          puLeaves[numPuLeaves++] = static_cast<uint16_t>(i);
        }
      }
    }

    UInt       bestPuMode  = 0;
    Distortion bestPuDistY = 0;
    uint64_t   bestPuCost  = FixedPointRdCost::kMaxCost;
    bool       bestLeafCbf = false;

    const Bool checkTsPu = slice.pps.useTransformSkip &&
                           (puArea.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize)) &&
                           (!m_trQuant.useTransformSkipFast() || m_trialCu.partSize == SIZE_NxN);

    for (Int modeIdx = 0; modeIdx < numModes; ++modeIdx)
    {
      const UInt candMode = rdModeList[modeIdx];
      m_trialCu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(candMode);

      Distortion modeDistY = 0;
      for (uint16_t li = 0; li < numPuLeaves; ++li)
      {
        RQTNode&      node     = m_trialCu.rqt.nodes[puLeaves[li]];
        const Area&   nodeArea = node.lumaArea;
        const Size    tuSize   = nodeArea.size();
        const Area    ctuOrigTuArea(nodeArea.x - m_streamCtuOrig.x,
                                    nodeArea.y - m_streamCtuOrig.y,
                                    nodeArea.width,
                                    nodeArea.height);
        const CPelBuf origBlk  = m_ctuOrig.subPlaneBuf(COMPONENT_Y, ctuOrigTuArea);
        PelBuf        tempReco(m_scratchReco.data(), tuSize.width, tuSize);
        TCoeff* const coeffPtr = m_trialCoeffs.y.data() + node.tb[COMPONENT_Y].coeffOffset;

        Distortion distTmp = 0;
        bool       cbfTmp  = false;
        intraCodingTuBlock(pic, slice, COMPONENT_Y, nodeArea, node.trDepth, false,
                           origBlk, tempReco, coeffPtr, cbfTmp, distTmp, m_searchQuantOp);
        node.tb[COMPONENT_Y].cbf           = cbfTmp;
        node.tb[COMPONENT_Y].transformSkip = false;
        modeDistY += distTmp;
      }

      uint32_t modeFracBits = 0u;
      if (m_trialCu.partSize == SIZE_NxN)
      {
        copyCuMetadataWithoutRqt(m_trialCu, m_puEstCu);
        m_puEstCu.rqt.nodes.clear();
        for (uint16_t li = 0; li < numPuLeaves; ++li)
        {
          m_puEstCu.rqt.nodes.push_back(m_trialCu.rqt.nodes[puLeaves[li]]);
        }
        modeFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
          m_rateTable, m_puEstCu, slice, true, false, (puIdx == 0u), Int(puIdx), lumaPred, compCoeffs);
      }
      else
      {
        modeFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
          m_rateTable, m_trialCu, slice, true, false, true, 0, lumaPred, compCoeffs);
      }

      const uint64_t modeCost = FixedPointRdCost::calcRdCostFracBitsQ16(modeFracBits, modeDistY, m_trialCu.qp);
      if (modeCost < bestPuCost)
      {
        bestPuCost  = modeCost;
        bestPuDistY = modeDistY;
        bestPuMode  = candMode;
        bestLeafCbf = m_trialCu.rqt.nodes[puLeaves[0]].tb[COMPONENT_Y].cbf;
        for (uint16_t li = 0; li < numPuLeaves; ++li)
        {
          const uint16_t            nIdx = puLeaves[li];
          const TransformBlockSlot& s    = m_trialCu.rqt.nodes[nIdx].tb[COMPONENT_Y];
          bestLeafFlags[nIdx]            = { s.cbf, s.transformSkip };
        }
        std::memcpy(m_bestPuCoeffY.data(), m_trialCoeffs.y.data() + puCoeffOffset, puSize.area() * sizeof(TCoeff));
        const CPelBuf srcRec = targetRecSubBuf(pic, COMPONENT_Y, puArea);
        PelBuf(m_bestPuRecoY.data(), static_cast<ptrdiff_t>(puSize.width), puSize).copyFrom(srcRec);
      }
    }

    // Winner-only, gradient-gated TransformSkip 4x4 check (skip if DCT winner is all-zero).
    if (checkTsPu && numPuLeaves == 1u && bestLeafCbf)
    {
      const uint32_t tsSlot = IntraPreAnalysis::CtuPreAnalysisTable::ts4x4SlotIndex(
        static_cast<uint32_t>(puArea.x - m_streamCtuOrig.x),
        static_cast<uint32_t>(puArea.y - m_streamCtuOrig.y));
      if (m_pre.preAnalysisTable().allowTs4x4[tsSlot] != 0u)
      {
        const uint16_t nIdx     = puLeaves[0];
        RQTNode&       node     = m_trialCu.rqt.nodes[nIdx];
        const Area&    nodeArea = node.lumaArea;
        const Size     tuSize   = nodeArea.size();
        const Area     ctuOrigTuArea(nodeArea.x - m_streamCtuOrig.x,
                                     nodeArea.y - m_streamCtuOrig.y,
                                     nodeArea.width,
                                     nodeArea.height);
        const CPelBuf  origBlk  = m_ctuOrig.subPlaneBuf(COMPONENT_Y, ctuOrigTuArea);
        PelBuf         tempReco(m_scratchReco.data(), tuSize.width, tuSize);
        TCoeff* const  coeffPtr = m_trialCoeffs.y.data() + node.tb[COMPONENT_Y].coeffOffset;

        m_trialCu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(bestPuMode);
        Distortion tsDist = 0;
        bool       tsCbf  = false;
        intraCodingTuBlock(pic, slice, COMPONENT_Y, nodeArea, node.trDepth, true,
                           origBlk, tempReco, coeffPtr, tsCbf, tsDist, m_searchQuantOp);
        if (tsCbf)
        {
          node.tb[COMPONENT_Y].cbf           = true;
          node.tb[COMPONENT_Y].transformSkip = true;
          uint32_t tsFracBits                = 0u;
          if (m_trialCu.partSize == SIZE_NxN)
          {
            copyCuMetadataWithoutRqt(m_trialCu, m_puEstCu);
            m_puEstCu.rqt.nodes.clear();
            m_puEstCu.rqt.nodes.push_back(node);
            tsFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
              m_rateTable, m_puEstCu, slice, true, false, (puIdx == 0u), Int(puIdx), lumaPred, compCoeffs);
          }
          else
          {
            tsFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
              m_rateTable, m_trialCu, slice, true, false, true, 0, lumaPred, compCoeffs);
          }
          const uint64_t tsCost = FixedPointRdCost::calcRdCostFracBitsQ16(tsFracBits, tsDist, m_trialCu.qp);
          if (tsCost < bestPuCost)
          {
            bestPuCost          = tsCost;
            bestPuDistY         = tsDist;
            bestLeafFlags[nIdx] = { true, true };
            std::memcpy(m_bestPuCoeffY.data(), coeffPtr, tuSize.area() * sizeof(TCoeff));
            PelBuf(m_bestPuRecoY.data(), static_cast<ptrdiff_t>(tuSize.width), tuSize).copyFrom(tempReco);
          }
        }
      }
    }

    totalDistY += bestPuDistY;
    m_trialCu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(bestPuMode);
    for (uint16_t li = 0; li < numPuLeaves; ++li)
    {
      const uint16_t      nIdx = puLeaves[li];
      TransformBlockSlot& s    = m_trialCu.rqt.nodes[nIdx].tb[COMPONENT_Y];
      s.cbf                    = bestLeafFlags[nIdx].cbf;
      s.transformSkip          = bestLeafFlags[nIdx].transformSkip;
    }
    std::memcpy(m_trialCoeffs.y.data() + puCoeffOffset, m_bestPuCoeffY.data(), puSize.area() * sizeof(TCoeff));
    const CPelBuf savedPuReco(m_bestPuRecoY.data(), static_cast<ptrdiff_t>(puSize.width), puSize);
    rec.subPlaneBuf(COMPONENT_Y, relPuArea).copyFrom(savedPuReco);
    targetRecSubBuf(pic, COMPONENT_Y, puArea).copyFrom(savedPuReco);
  }

  outDistY = totalDistY;
}

void IntraRdoSearch::estIntraPredChroma(Picture&     pic,
                                         const Slice& slice,
                                         YuvView      rec,
                                         Distortion&  outDistC)
{
  const UInt   numComps     = getNumberValidComponents(pic.chromaFormat);
  const Size   chromaCuSize = lumaToChroma420(m_trialCu.lumaArea.size());
  const Area   relCuArea(0, 0, m_trialCu.lumaArea.width, m_trialCu.lumaArea.height);
  const size_t chromaCuPels = chromaCuSize.area();

  UInt uiModeList[NUM_CHROMA_MODE]{};
  Int  numChromaModes = NUM_CHROMA_MODE;
  if (m_trialCu.lumaArea.width <= 8u)
  {
    const UInt lumaMode = m_trialCu.pus[0].lumaIntraMode;
    uiModeList[0]       = DM_CHROMA_IDX;
    uiModeList[1]       = (lumaMode == PLANAR_IDX) ? DC_IDX : PLANAR_IDX;
    numChromaModes      = 2;
  }
  else
  {
    getAllowedChromaDirs(m_trialCu.pus[0].lumaIntraMode, uiModeList);
#ifdef EDABK_RMD_RECON_REF
    if (numComps > 1u)
    {
      const UInt cw   = chromaCuSize.width;
      const UInt chH  = chromaCuSize.height;
      const UInt roiW = (cw << 1u) + 1u;
      const Int  bdC  = slice.sps.bitDepths.recon[CHANNEL_TYPE_CHROMA];
      const Area ctuOrigCuArea(m_trialCu.lumaArea.x - m_streamCtuOrig.x,
                               m_trialCu.lumaArea.y - m_streamCtuOrig.y,
                               m_trialCu.lumaArea.width,
                               m_trialCu.lumaArea.height);
      PelBuf   predBuf(m_scratch.pred.data(), static_cast<ptrdiff_t>(cw), chromaCuSize);
      uint32_t sad4[4] = {};

      for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
      {
        const ComponentID compID = ComponentID(ch);
        // Use the unfiltered outer CU boundary to avoid intra-CU TU reconstruction dependencies.
        initIntraPattern(pic, slice, compID, m_trialCu.lumaArea, m_trialCu.ctuRsAddr, false, m_trialCu);
        const CPelBuf refBuf(m_scratch.unfilteredRef.data(), static_cast<ptrdiff_t>(roiW), roiW, roiW);
        const CPelBuf origBlk = m_ctuOrig.subPlaneBuf(compID, ctuOrigCuArea);
        for (Int m = 0; m < 4; ++m)
        {
          EDABK_BENCH_ADD_CHROMA_SAD_SAMPLES(cw, chH);
          predictIntra(refBuf, predBuf, uiModeList[m], CHANNEL_TYPE_CHROMA, bdC, true);
          uint32_t sad = 0u;
          for (UInt y = 0u; y < chH; ++y)
          {
            const Pel* oRow = origBlk.row(y);
            const Pel* pRow = predBuf.row(y);
            for (UInt x = 0u; x < cw; ++x)
            {
              const int32_t d = static_cast<int32_t>(oRow[x]) - static_cast<int32_t>(pRow[x]);
              sad += static_cast<uint32_t>((d < 0) ? -d : d);
            }
          }
          sad4[m] += sad;
        }
      }

      UInt      keptModes[NUM_CHROMA_MODE]{};
      const Int keptCount = selectChromaModesFromSad4(uiModeList, sad4, kChromaSadKeepCount, keptModes);

#ifndef NDEBUG
      {
        uint32_t sad5[NUM_CHROMA_MODE] = {};
        for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
        {
          const ComponentID compID = ComponentID(ch);
          initIntraPattern(pic, slice, compID, m_trialCu.lumaArea, m_trialCu.ctuRsAddr, false, m_trialCu);
          const CPelBuf refBuf(m_scratch.unfilteredRef.data(), static_cast<ptrdiff_t>(roiW), roiW, roiW);
          const CPelBuf origBlk = m_ctuOrig.subPlaneBuf(compID, ctuOrigCuArea);
          for (Int m = 0; m < NUM_CHROMA_MODE; ++m)
          {
            predictIntra(refBuf, predBuf, kChromaParallelFixed5[static_cast<size_t>(m)], CHANNEL_TYPE_CHROMA, bdC, true);
            uint32_t sad = 0u;
            for (UInt y = 0u; y < chH; ++y)
            {
              const Pel* oRow = origBlk.row(y);
              const Pel* pRow = predBuf.row(y);
              for (UInt x = 0u; x < cw; ++x)
              {
                const int32_t d = static_cast<int32_t>(oRow[x]) - static_cast<int32_t>(pRow[x]);
                sad += static_cast<uint32_t>((d < 0) ? -d : d);
              }
            }
            sad5[m] += sad;
          }
        }
        UInt      parModes[NUM_CHROMA_MODE]{};
        const Int parCount = selectChromaModesFromSad5(
          m_trialCu.pus[0].lumaIntraMode, sad5, kChromaSadKeepCount, parModes);
        assert(parCount == keptCount);
        for (Int i = 0; i < keptCount; ++i)
        {
          assert(parModes[i] == keptModes[i]);
        }
      }
#endif

      for (Int i = 0; i < keptCount; ++i)
      {
        uiModeList[i] = keptModes[i];
      }
      numChromaModes = keptCount;
    }
#endif
  }

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  std::array<ChromaNodeFlags, kMaxRqtNodesPerCtu> bestChromaFlags{};
  const size_t                                    numNodes = m_trialCu.rqt.nodes.size();

  UInt       bestMode = 0;
  Distortion bestDist = 0;
  uint64_t   bestCost = FixedPointRdCost::kMaxCost;

  for (Int uiMode = 0; uiMode < numChromaModes; ++uiMode)
  {
    Distortion uiDist         = 0;
    m_trialCu.chromaIntraMode = static_cast<uint8_t>(uiModeList[uiMode]);

    for (size_t nodeIdx = 0; nodeIdx < numNodes; ++nodeIdx)
    {
      RQTNode& node = m_trialCu.rqt.nodes[nodeIdx];
      if (!node.tb[COMPONENT_Cb].present)
      {
        continue;
      }

      const UInt trDepthCbfCtx = node.trDepth + (node.isSplit ? 1u : 0u);
      const Area relLumaArea(node.lumaArea.x - m_trialCu.lumaArea.x,
                             node.lumaArea.y - m_trialCu.lumaArea.y,
                             node.lumaArea.width,
                             node.lumaArea.height);
      for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
      {
        const ComponentID   compID    = ComponentID(ch);
        TransformBlockSlot& slot      = node.tb[compID];
        TCoeff* const       candCoeff = m_trialCoeffs.data(compID) + slot.coeffOffset;
        const Area          ctuOrigLumaArea(node.lumaArea.x - m_streamCtuOrig.x,
                                            node.lumaArea.y - m_streamCtuOrig.y,
                                            node.lumaArea.width,
                                            node.lumaArea.height);
        const CPelBuf       origBlk   = m_ctuOrig.subPlaneBuf(compID, ctuOrigLumaArea);
        PelBuf              recoBlk   = rec.subPlaneBuf(compID, relLumaArea);

        Distortion singleDistCTmp = 0;
        bool       leafCbfTmp     = false;
        intraCodingTuBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, false,
                           origBlk, recoBlk, candCoeff, leafCbfTmp, singleDistCTmp, m_searchQuantOp);
        slot.cbf           = leafCbfTmp;
        slot.transformSkip = false;
        uiDist += singleDistCTmp;
      }
    }

    const Int      dummyPred[NUM_MOST_PROBABLE_MODES] = {};
    const uint32_t fracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
      m_rateTable, m_trialCu, slice, false, true, true, -1, dummyPred, compCoeffs);
    const uint64_t dCost = FixedPointRdCost::calcRdCostFracBitsQ16(fracBits, uiDist, m_trialCu.qp);

    if (dCost < bestCost)
    {
      bestCost = dCost;
      bestDist = uiDist;
      bestMode = uiModeList[uiMode];
      for (size_t i = 0; i < numNodes; ++i)
      {
        const RQTNode& n = m_trialCu.rqt.nodes[i];
        bestChromaFlags[i] = {
          n.tb[COMPONENT_Cb].present, n.tb[COMPONENT_Cb].cbf, n.tb[COMPONENT_Cb].transformSkip,
          n.tb[COMPONENT_Cr].present, n.tb[COMPONENT_Cr].cbf, n.tb[COMPONENT_Cr].transformSkip,
        };
      }
      for (UInt c = COMPONENT_Cb; c < numComps; ++c)
      {
        const ComponentID compID = ComponentID(c);
        const UInt        idx    = c - COMPONENT_Cb;
        std::memcpy(m_bestChromaCoeff[idx].data(), m_trialCoeffs.data(compID), chromaCuPels * sizeof(TCoeff));
        PelBuf(m_bestChromaReco[idx].data(), static_cast<ptrdiff_t>(chromaCuSize.width), chromaCuSize)
          .copyFrom(rec.subPlaneBuf(compID, relCuArea));
      }
    }
  }

  m_trialCu.chromaIntraMode = static_cast<uint8_t>(bestMode);
  for (size_t i = 0; i < numNodes; ++i)
  {
    RQTNode& n = m_trialCu.rqt.nodes[i];
    if (bestChromaFlags[i].cbPresent)
    {
      n.tb[COMPONENT_Cb].cbf           = bestChromaFlags[i].cbCbf;
      n.tb[COMPONENT_Cb].transformSkip = bestChromaFlags[i].cbTs;
    }
    if (bestChromaFlags[i].crPresent)
    {
      n.tb[COMPONENT_Cr].cbf           = bestChromaFlags[i].crCbf;
      n.tb[COMPONENT_Cr].transformSkip = bestChromaFlags[i].crTs;
    }
  }

  for (UInt c = COMPONENT_Cb; c < numComps; ++c)
  {
    const ComponentID compID = ComponentID(c);
    const UInt        idx    = c - COMPONENT_Cb;
    std::memcpy(m_trialCoeffs.data(compID), m_bestChromaCoeff[idx].data(), chromaCuPels * sizeof(TCoeff));
    const CPelBuf savedView(m_bestChromaReco[idx].data(), static_cast<ptrdiff_t>(chromaCuSize.width), chromaCuSize);
    rec.subPlaneBuf(compID, relCuArea).copyFrom(savedView);
    targetRecSubBuf(pic, compID, lumaToComponent420(m_trialCu.lumaArea, compID)).copyFrom(savedView);
  }

  // Winner-only TransformSkip 4x4 check for chroma. If an earlier chroma TB in this CU switches to TS,
  // re-encode subsequent TBs of that component causally against the updated reconstruction.
  bool anyPriorChanged[2] = { false, false };
  for (size_t nodeIdx = 0; nodeIdx < numNodes; ++nodeIdx)
  {
    RQTNode& node = m_trialCu.rqt.nodes[nodeIdx];
    if (!node.tb[COMPONENT_Cb].present)
    {
      continue;
    }
    const Size chromaSize = node.tb[COMPONENT_Cb].tbSize;
    Bool checkTransformSkip = slice.pps.useTransformSkip &&
                              (chromaSize.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
    if (m_trQuant.useTransformSkipFast() && checkTransformSkip)
    {
      const UInt lumaWidthForTsFast = node.isSplit ? (node.lumaArea.width >> 1) : node.lumaArea.width;
      checkTransformSkip &= (lumaWidthForTsFast <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
      if (checkTransformSkip)
      {
        Int nbLumaSkip = 0;
        if (node.isSplit)
        {
          for (int16_t childIdx : node.childIdx)
          {
            nbLumaSkip += m_trialCu.rqt.nodes[static_cast<size_t>(childIdx)].tb[COMPONENT_Y].transformSkip ? 1 : 0;
          }
        }
        else
        {
          nbLumaSkip += node.tb[COMPONENT_Y].transformSkip ? 1 : 0;
        }
        checkTransformSkip &= (nbLumaSkip > 0);
      }
    }
    if (!checkTransformSkip && !anyPriorChanged[0] && !anyPriorChanged[1])
    {
      continue;
    }

    const UInt   trDepthCbfCtx = node.trDepth + (node.isSplit ? 1u : 0u);
    const size_t chromaPels    = chromaSize.area();
    const Area   relLumaArea(node.lumaArea.x - m_trialCu.lumaArea.x,
                             node.lumaArea.y - m_trialCu.lumaArea.y,
                             node.lumaArea.width,
                             node.lumaArea.height);
    const Area   ctuOrigLumaArea(node.lumaArea.x - m_streamCtuOrig.x,
                                 node.lumaArea.y - m_streamCtuOrig.y,
                                 node.lumaArea.width,
                                 node.lumaArea.height);
    const Int    bitDepth      = slice.sps.bitDepths.recon[CHANNEL_TYPE_CHROMA];

    for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
    {
      const ComponentID   compID = ComponentID(ch);
      const UInt          idx    = ch - COMPONENT_Cb;
      TransformBlockSlot& slot   = node.tb[compID];

      TCoeff* const candCoeff = m_trialCoeffs.data(compID) + slot.coeffOffset;
      const CPelBuf origBlk   = m_ctuOrig.subPlaneBuf(compID, ctuOrigLumaArea);
      PelBuf        recoBlk   = rec.subPlaneBuf(compID, relLumaArea);
      const Int     qpOff     = slice.pps.chromaQpOffset[compID];

      Distortion dctDist = 0;
      if (anyPriorChanged[idx])
      {
        const Distortion staleDist = FixedPointRdCost::calcWeightedSse(
          bitDepth, recoBlk, origBlk, compID, m_trialCu.qp, qpOff, pic.chromaFormat);
        bool dctCbf = false;
        intraCodingTuBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, false,
                           origBlk, recoBlk, candCoeff, dctCbf, dctDist, m_searchQuantOp);
        slot.cbf           = dctCbf;
        slot.transformSkip = false;
        bestDist           = bestDist - staleDist + dctDist;
      }

      if (!checkTransformSkip || !slot.cbf)
      {
        continue;
      }

      if (!anyPriorChanged[idx])
      {
        dctDist = FixedPointRdCost::calcWeightedSse(
          bitDepth, recoBlk, origBlk, compID, m_trialCu.qp, qpOff, pic.chromaFormat);
      }
      const uint32_t dctFracBits = StaticRateEstimator::estimateIntraChromaBlockFracBits(
        m_rateTable, m_trialCu, compID, true, false,
        CCoeffBuf(candCoeff, static_cast<ptrdiff_t>(chromaSize.width), chromaSize), slice);
      const uint64_t dctCost = FixedPointRdCost::calcRdCostFracBitsQ16(dctFracBits, dctDist, m_trialCu.qp);

      std::memcpy(m_bestTuCoeff.data(), candCoeff, chromaPels * sizeof(TCoeff));
      PelBuf(m_bestTuReco.data(), static_cast<ptrdiff_t>(chromaSize.width), chromaSize).copyFrom(recoBlk);

      Distortion tsDist = 0;
      bool       tsCbf  = false;
      intraCodingTuBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, true,
                         origBlk, recoBlk, candCoeff, tsCbf, tsDist, m_searchQuantOp);
      bool keepTs = false;
      if (tsCbf)
      {
        slot.cbf           = true;
        slot.transformSkip = true;
        const uint32_t tsFracBits = StaticRateEstimator::estimateIntraChromaBlockFracBits(
          m_rateTable, m_trialCu, compID, true, true,
          CCoeffBuf(candCoeff, static_cast<ptrdiff_t>(chromaSize.width), chromaSize), slice);
        const uint64_t tsCost = FixedPointRdCost::calcRdCostFracBitsQ16(tsFracBits, tsDist, m_trialCu.qp);
        if (tsCost < dctCost)
        {
          keepTs               = true;
          anyPriorChanged[idx] = true;
          bestDist             = bestDist - dctDist + tsDist;
        }
      }

      if (!keepTs)
      {
        std::memcpy(candCoeff, m_bestTuCoeff.data(), chromaPels * sizeof(TCoeff));
        const CPelBuf savedView(m_bestTuReco.data(), static_cast<ptrdiff_t>(chromaSize.width), chromaSize);
        recoBlk.copyFrom(savedView);
        targetRecSubBuf(pic, compID, lumaToComponent420(node.lumaArea, compID)).copyFrom(savedView);
        slot.cbf           = true;
        slot.transformSkip = false;
      }
    }
  }

  outDistC = bestDist;
}

IntraRdoSearch::Trial IntraRdoSearch::evaluate(Picture& pic, const Slice& slice, UInt ctuRsAddr, const Area& cuArea,
                                                uint32_t depth, PartSize partSize, YuvView rec)
{
  m_trialCu.cuId                = INVALID_CU_ID;
  m_trialCu.ctuRsAddr           = ctuRsAddr;
  m_trialCu.sliceStartCtuTsAddr = slice.sliceCurStartCtuTsAddr;
  m_trialCu.tileIdx             = pic.tileIdxMap[ctuRsAddr];
  m_trialCu.lumaArea            = cuArea;
  m_trialCu.cuDepth             = static_cast<uint8_t>(depth);
  m_trialCu.partSize            = partSize;
  m_trialCu.qp                  = static_cast<int8_t>(slice.sliceQp);
  m_trialCu.chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);

  if (partSize == SIZE_NxN)
  {
    m_trialCu.numPUs = 4u;
    const UInt hw    = cuArea.width >> 1;
    const UInt hh    = cuArea.height >> 1;
    for (UInt j = 0; j < 4u; ++j)
    {
      m_trialCu.pus[j].lumaArea = Area(cuArea.x + static_cast<Int>((j & 1u) * hw),
                                       cuArea.y + static_cast<Int>((j >> 1u) * hh),
                                       hw,
                                       hh);
      m_trialCu.pus[j].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
    }
  }
  else
  {
    m_trialCu.numPUs               = 1u;
    m_trialCu.pus[0].lumaArea      = cuArea;
    m_trialCu.pus[0].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
  }

  const size_t lumaSamples   = cuArea.size().area();
  const size_t chromaSamples = lumaToChroma420(cuArea.size()).area();
  std::memset(m_trialCoeffs.y.data(), 0, lumaSamples * sizeof(TCoeff));
  std::memset(m_trialCoeffs.cb.data(), 0, chromaSamples * sizeof(TCoeff));
  std::memset(m_trialCoeffs.cr.data(), 0, chromaSamples * sizeof(TCoeff));

  buildDeterministicRqtDepth1(cuArea, partSize, slice.sps.quadtreeTULog2MaxSize);

  Distortion distY = 0;
  estIntraPredLuma(pic, slice, rec, distY);

  {
    const Area localArea(0, 0, cuArea.width, cuArea.height);
    targetRecSubBuf(pic, COMPONENT_Y, cuArea).copyFrom(rec.subPlaneBuf(COMPONENT_Y, localArea));
  }

  Distortion distC = 0;
  if (pic.chromaFormat != CHROMA_400)
  {
    estIntraPredChroma(pic, slice, rec, distC);
  }
  const Distortion totalDist = distY + distC;

  Int lumaPreds[4][NUM_MOST_PROBABLE_MODES] = {};
  for (UInt j = 0; j < m_trialCu.numPUs; ++j)
  {
    std::array<int32_t, 3> mpm{};
    deriveIntraLumaMPM(pic.pcs, m_trialCu.pus[j].lumaArea.pos(), m_trialCu.sliceStartCtuTsAddr, m_trialCu.tileIdx,
                       &m_trialCu, mpm);
    for (UInt k = 0; k < NUM_MOST_PROBABLE_MODES; ++k)
    {
      lumaPreds[j][k] = mpm[k];
    }
  }

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  const uint32_t totalFracBits = StaticRateEstimator::estimateIntraCuFracBits(m_rateTable, m_trialCu, slice, lumaPreds, compCoeffs);
  return { m_trialCu, m_trialCoeffs, totalDist, totalFracBits };
}

uint16_t IntraRdoSearch::buildMinimalZeroRqt(const Area& cuArea,
                                             UInt        tuLog2Max,
                                             RQTNode*    outNodes,
                                             uint16_t    maxNodes)
{
  assert(outNodes != nullptr && maxNodes >= 1u);
  uint16_t count = 0u;
  RQTNode  root;
  root.lumaArea  = cuArea;
  root.parentIdx = -1;
  root.trDepth   = 0u;
  outNodes[count++] = root;

  for (uint16_t idx = 0u; idx < count; ++idx)
  {
    const Area    nodeArea    = outNodes[idx].lumaArea;
    const uint8_t trDepth     = outNodes[idx].trDepth;
    const UInt    log2TrSize  = static_cast<UInt>(g_aucConvertToBit[nodeArea.width]) + 2u;
    const bool    forcedSplit = (log2TrSize > tuLog2Max);

    outNodes[idx].isSplit       = forcedSplit;
    outNodes[idx].splitSignaled = false;

    if (forcedSplit)
    {
      const uint32_t hw = nodeArea.width >> 1;
      const uint32_t hh = nodeArea.height >> 1;
      for (uint32_t q = 0u; q < 4u; ++q)
      {
        assert(count < maxNodes);
        const int16_t childIdx = static_cast<int16_t>(count);
        outNodes[idx].childIdx[q] = childIdx;

        RQTNode child;
        child.lumaArea  = Area(nodeArea.x + static_cast<Int>((q & 1u) * hw),
                               nodeArea.y + static_cast<Int>((q >> 1u) * hh),
                               hw,
                               hh);
        child.parentIdx = static_cast<int16_t>(idx);
        child.trDepth   = static_cast<uint8_t>(trDepth + 1u);
        outNodes[count++] = child;
      }
    }
    else
    {
      const uint32_t      relX = static_cast<uint32_t>(nodeArea.x - cuArea.x);
      const uint32_t      relY = static_cast<uint32_t>(nodeArea.y - cuArea.y);
      TransformBlockSlot& slot = outNodes[idx].tb[COMPONENT_Y];
      slot.present             = true;
      slot.cbf                 = false;
      slot.transformSkip       = false;
      slot.tbSize              = nodeArea.size();
      slot.coeffOffset         = zOrderInCtu4x4(relX, relY) * 16u;
    }
  }

  for (uint16_t idx = 0u; idx < count; ++idx)
  {
    RQTNode& node = outNodes[idx];
    if ((!node.isSplit && node.lumaArea.width >= 8u) || (node.isSplit && node.lumaArea.width == 8u))
    {
      const uint32_t relX    = static_cast<uint32_t>(node.lumaArea.x - cuArea.x);
      const uint32_t relY    = static_cast<uint32_t>(node.lumaArea.y - cuArea.y);
      const uint32_t offsetC = zOrderInCtu4x4(relX, relY) * 4u;
      const Size     tbSize  = lumaToChroma420(node.lumaArea.size());
      for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
      {
        TransformBlockSlot& slot = node.tb[comp];
        slot.present             = true;
        slot.cbf                 = false;
        slot.transformSkip       = false;
        slot.tbSize              = tbSize;
        slot.coeffOffset         = offsetC;
      }
    }
  }
  (void)maxNodes;
  return count;
}

void IntraRdoSearch::reconstructTuFromCoeffs(Picture&                  pic,
                                             const Slice&              slice,
                                             const CodingUnit&         leafCu,
                                             const Area&               tuLumaArea,
                                             ComponentID               compID,
                                             const TransformBlockSlot& slot,
                                             const TCoeff*             coeffBuf,
                                             YuvView                   ctuRecView,
                                             const Position&           ctuOrig)
{
  const Bool        bIsLuma    = isLuma(compID);
  const ChannelType chType     = toChannelType(compID);
  const Int         bitDepth   = slice.sps.bitDepths.recon[chType];
  const Size        tuSize     = slot.tbSize;
  const UInt        log2TrSize = static_cast<UInt>(g_aucConvertToBit[tuSize.width]) + 2u;
  const UInt        chMode     = bIsLuma ? leafCu.puAtLuma(tuLumaArea.pos()).lumaIntraMode
                                         : leafCu.resolvedChromaDir();

  assert(tuSize.area() <= kMaxTuPels);
  PelBuf predBuf(m_scratch.pred.data(), tuSize.width, tuSize);
  PelBuf resiBuf(m_scratchResi.data(), tuSize.width, tuSize);

  const Bool bUseFiltered = shouldFilterIntraReferences(
    compID, chMode, tuSize.width, tuSize.height, pic.chromaFormat, slice.sps.intraSmoothingDisabled);
  initIntraPattern(pic, slice, compID, tuLumaArea, leafCu.ctuRsAddr, bUseFiltered, leafCu);

  const UInt    roiWidth  = (tuSize.width << 1) + 1;
  const UInt    roiHeight = (tuSize.height << 1) + 1;
  const CPelBuf refBuf((bUseFiltered ? m_scratch.filteredRef : m_scratch.unfilteredRef).data(),
                       roiWidth, roiWidth, roiHeight);
  predictIntra(refBuf, predBuf, chMode, chType, bitDepth, true);

  if (slot.cbf)
  {
    const QpParam cQP(leafCu.qp,
                      chType,
                      slice.sps.qpBDOffset[chType],
                      isChroma(compID) ? slice.pps.chromaQpOffset[compID] : 0,
                      pic.chromaFormat);

    TuQuantParams quantParams;
    quantParams.compID                   = compID;
    quantParams.log2TrSize               = log2TrSize;
    quantParams.scalingListType          = getScalingListType(MODE_INTRA, compID);
    quantParams.channelBitDepth          = bitDepth;
    quantParams.maxLog2TrDynamicRange    = slice.sps.maxLog2TrDynamicRange[chType];
    quantParams.isIntraSlice             = slice.isIntra();
    quantParams.isIntraCu                = true;
    quantParams.useTransformSkip         = slot.transformSkip;
    quantParams.useDst                   = bIsLuma;
    quantParams.isTransquantBypass       = false;
    quantParams.rotateResidual           = slice.sps.transformSkipRotation && (tuSize.width == 4 && tuSize.height == 4);
    quantParams.extendedPrecision        = slice.sps.extendedPrecision;
    quantParams.signDataHiding           = slice.pps.signDataHidingEnabled;
    quantParams.persistentRiceAdaptation = slice.sps.persistentRiceAdaptation;
    quantParams.golombRiceStatsIdx       = (isChroma(compID) ? 2u : 0u) + (slot.transformSkip ? 1u : 0u);
    quantParams.useRootCbfCtx            = false;
    quantParams.qtCbfCtx                 = 0u;
    getTUEntropyCodingParameters(quantParams.codingParameters, tuSize.width, tuSize.height, compID,
                                 deriveIntraScanType(tuSize.width, compID, Int(chMode)),
                                 slice.sps.transformSkipContext && slot.transformSkip);

    const CCoeffBuf cCoeff(coeffBuf, static_cast<ptrdiff_t>(tuSize.width), tuSize);
    m_trQuant.inverseBlock(quantParams, resiBuf, cCoeff, cQP);
  }
  else
  {
    for (UInt y = 0u; y < resiBuf.height; ++y)
    {
      std::memset(resiBuf.row(y), 0, sizeof(Pel) * resiBuf.width);
    }
  }

  const Area relCtuArea(tuLumaArea.x - ctuOrig.x, tuLumaArea.y - ctuOrig.y, tuLumaArea.width, tuLumaArea.height);
  PelBuf     ctuRecBuf = ctuRecView.subPlaneBuf(compID, relCtuArea);
  PelBuf     canvasBuf = targetRecSubBuf(pic, compID, lumaToComponent420(tuLumaArea, compID));
  reconstructTuBlock(predBuf, resiBuf, ctuRecBuf, canvasBuf, bitDepth);
}
