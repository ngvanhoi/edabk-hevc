#include "IntraSearch.h"

#include "BinEncoder.h"
#include "CABACWriter.h"
#include "CommonLib/BenchCounters.h"
#include "CommonLib/Buffer.h"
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

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <utility>
#include <vector>

namespace
{

void computeResidual(CPelBuf orig, CPelBuf pred, PelBuf resi)
{
  for (UInt y = 0; y < resi.height; ++y)
  {
    const Pel* origRow = orig.row(y);
    const Pel* predRow = pred.row(y);
    Pel*       resiRow = resi.row(y);
    for (UInt x = 0; x < resi.width; ++x)
    {
      resiRow[x] = origRow[x] - predRow[x];
    }
  }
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
      recoRow[x]       = sample;
      recPicRow[x]     = sample;
    }
  }
}

bool isCandidateRqtSplitSignaled(uint8_t  trDepth,
                                 uint32_t log2TrSize,
                                 PartSize partSize,
                                 uint32_t tuLog2Min,
                                 uint32_t tuLog2Max,
                                 uint32_t cuMinTuLog2)
{
  if (partSize == SIZE_NxN && trDepth == 0u)
  {
    return false;
  }
  if (log2TrSize > tuLog2Max)
  {
    return false;
  }
  if (log2TrSize == tuLog2Min || log2TrSize == cuMinTuLog2)
  {
    return false;
  }
  return true;
}

UInt quadtreeTULog2MinSizeInCU(const CodingUnit& cu, const Slice& slice)
{
  const UInt log2CbSize         = static_cast<UInt>(g_aucConvertToBit[cu.lumaArea.width]) + 2u;
  const UInt quadtreeTUMaxDepth = slice.sps.quadtreeTUMaxDepthIntra;
  const Int  intraSplitFlag     = (cu.partSize == SIZE_NxN) ? 1 : 0;

  UInt log2MinTUSizeInCU = 0u;
  if (log2CbSize < (slice.sps.quadtreeTULog2MinSize + quadtreeTUMaxDepth - 1u + static_cast<UInt>(intraSplitFlag)))
  {
    log2MinTUSizeInCU = slice.sps.quadtreeTULog2MinSize;
  }
  else
  {
    log2MinTUSizeInCU = log2CbSize - (quadtreeTUMaxDepth - 1u + static_cast<UInt>(intraSplitFlag));
    if (log2MinTUSizeInCU > slice.sps.quadtreeTULog2MaxSize)
    {
      log2MinTUSizeInCU = slice.sps.quadtreeTULog2MaxSize;
    }
  }
  return log2MinTUSizeInCU;
}

IntraCoeffSource makeCandCoeffSource(const CuCandidate& cand)
{
  IntraCoeffSource src;
  src.useRealCoeff = true;
  for (UInt comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
  {
    src.realCoeff[comp] = cand.coeffs[comp].empty() ? nullptr : cand.coeffs[comp].data();
  }
  return src;
}

void appendSubtreeNodes(const std::vector<RQTNode>& src,
                        int16_t                     rootParentIdx,
                        std::vector<RQTNode>&       dst,
                        int16_t&                    outRootIdx)
{
  const int16_t base = static_cast<int16_t>(dst.size());
  outRootIdx         = base;
  for (const RQTNode& n : src)
  {
    RQTNode copy   = n;
    copy.parentIdx = (n.parentIdx < 0) ? rootParentIdx : static_cast<int16_t>(base + n.parentIdx);
    for (UInt q = 0; q < 4; ++q)
    {
      if (copy.childIdx[q] >= 0)
      {
        copy.childIdx[q] = static_cast<int16_t>(base + copy.childIdx[q]);
      }
    }
    dst.push_back(copy);
  }
}

void initChromaSlots420(CuCandidate& cand)
{
  for (RQTNode& node : cand.cu.rqt.nodes)
  {
    if ((!node.isSplit && node.lumaArea.width >= 8u) || (node.isSplit && node.lumaArea.width == 8u))
    {
      const uint32_t relX    = static_cast<uint32_t>(node.lumaArea.x - cand.cu.lumaArea.x);
      const uint32_t relY    = static_cast<uint32_t>(node.lumaArea.y - cand.cu.lumaArea.y);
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

void updateCandList(UInt mode, Double cost, UInt fastCandNum, UInt* candModeList, Double* candCostList)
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

} // namespace

IntraSearch::IntraSearch(TrQuant&      trQuant,
                         const RdCost& rdCost,
                         CabacRdState& cabacRd,
                         bool          fastUdiUseMpm,
                         UInt          rdPenalty)
  : m_trQuant(trQuant)
  , m_rdCost(rdCost)
  , m_cabacRd(cabacRd)
  , m_fastUdiUseMpm(fastUdiUseMpm)
  , m_rdPenalty(rdPenalty)
{
  constexpr size_t refSpan = 2 * MAX_CU_SIZE + 1;
  m_unfilteredRef.resize(refSpan * refSpan);
  m_filteredRef.resize(refSpan * refSpan);
  for (auto& buf : m_sharedPredTransformSkip)
  {
    buf.resize(MAX_CU_SIZE * MAX_CU_SIZE);
  }
  m_scratchPred.resize(MAX_CU_SIZE * MAX_CU_SIZE);
  m_scratchResi.resize(MAX_CU_SIZE * MAX_CU_SIZE);
  m_scratchReco.resize(MAX_CU_SIZE * MAX_CU_SIZE);
}

void IntraSearch::loadCabac(UInt depth, Int slot)
{
  m_cabacRd.goOn.load(m_cabacRd.levels[depth][slot]);
}

void IntraSearch::storeCabac(UInt depth, Int slot)
{
  m_cabacRd.goOn.store(m_cabacRd.levels[depth][slot]);
}

void IntraSearch::initIntraPattern(const Picture&    pic,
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
  Int  numAvail = 0;
  buildIntraRefAvailabilityFlags(pic.pcs, tbLumaArea, ctuRsAddr, slice.sliceCurStartCtuTsAddr,
                                 pic.tileIdxMap[ctuRsAddr], bNeighborFlags, numAvail, &activeCandCU);

  // buildIntraRefAvailabilityFlags always indexes bNeighborFlags in 4x4 luma units.
  constexpr Int iBaseUnitSize = 4;
  const Int  iUnitWidth      = iBaseUnitSize >> scaleX;
  const Int  iUnitHeight     = iBaseUnitSize >> scaleY;
  const UInt uiROIWidth      = (compWidth << 1) + 1;
  const UInt uiROIHeight     = (compHeight << 1) + 1;
  const Int  bitDepthChannel = slice.sps.bitDepths.recon[chType];

  const CPelBuf reconstructed = pic.recBuf(compID);
  const Position origin(tbLumaArea.x >> scaleX, tbLumaArea.y >> scaleY);
  PelBuf         reference(m_unfilteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);

  prepareIntraReferences(reconstructed, origin, { UInt(iUnitWidth), UInt(iUnitHeight) },
                         bNeighborFlags, bitDepthChannel, 0, reference);

  if (bFilterRefSamples)
  {
    PelBuf filtered(m_filteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);
    filterIntraReferences(reference, filtered, bitDepthChannel,
                          isLuma(chType) && slice.sps.useStrongIntraSmoothing);
  }
}

Int IntraSearch::selectLumaRoughModes(const Picture&     pic,
                                      const Slice&       slice,
                                      const Area&        puArea,
                                      CPelBuf            origPu,
                                      UInt               puIdx,
                                      Double             sqrtLambdaForFirstPass,
                                      const CuCandidate& cand,
                                      UInt               uiRdModeList[FAST_UDI_MAX_RDMODE_NUM])
{
  const Int  numModesAvailable = 35;
  const UInt uiWidthBit        = static_cast<UInt>(g_aucConvertToBit[puArea.width]) + 1u;
  Int        numModesForFullRD = m_fastUdiUseMpm
                                 ? g_aucIntraModeNumFast_UseMPM[uiWidthBit]
                                 : g_aucIntraModeNumFast_NotUseMPM[uiWidthBit];

  initIntraPattern(pic, slice, COMPONENT_Y, puArea, cand.cu.ctuRsAddr, true, cand.cu);

  if (numModesForFullRD == numModesAvailable)
  {
    for (Int i = 0; i < numModesForFullRD; ++i)
    {
      uiRdModeList[i] = UInt(i);
    }
    return numModesForFullRD;
  }

  assert(numModesForFullRD < numModesAvailable);

  Double candCostList[FAST_UDI_MAX_RDMODE_NUM];
  for (Int i = 0; i < numModesForFullRD; ++i)
  {
    candCostList[i] = MAX_DOUBLE;
  }

  const Int  bitDepth  = slice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
  const UInt roiWidth  = (puArea.width << 1) + 1;
  const UInt roiHeight = (puArea.height << 1) + 1;
  const CPelBuf unfilteredBuf(m_unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
  const CPelBuf filteredBuf(m_filteredRef.data(), roiWidth, roiWidth, roiHeight);
  PelBuf        predBuf(m_scratchPred.data(), puArea.width, puArea.size());

  Int     mpm[NUM_MOST_PROBABLE_MODES] = { -1, -1, -1 };
  int32_t uniquePredCount              = -1;
  {
    std::array<int32_t, 3> modelMpm{};
    deriveIntraLumaMPM(pic.pcs, puArea.pos(), cand.cu.sliceStartCtuTsAddr, cand.cu.tileIdx,
                       &cand.cu, modelMpm, &uniquePredCount);
    for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
    {
      mpm[i] = modelMpm[i];
    }
  }

  EDABK_BENCH_INC_RMD();
  EDABK_BENCH_ADD_RMD_CANDIDATES(static_cast<uint32_t>(numModesAvailable));
  for (Int modeIdx = 0; modeIdx < numModesAvailable; ++modeIdx)
  {
    const UInt uiMode     = UInt(modeIdx);
    const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puArea.width, puArea.height,
                                                        pic.chromaFormat, slice.sps.intraSmoothingDisabled);
    predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, bitDepth, true);

    EDABK_BENCH_ADD_SATD_SAMPLES(puArea.width, puArea.height);
    const Distortion uiSad    = RdCost::calcHad(bitDepth, origPu, predBuf);
    const UInt       modeBits = CABACWriter(m_cabacRd.goOn).estimateLumaModeBits(
      m_cabacRd.levels[cand.cu.cuDepth][CI_CURR_BEST], uiMode, mpm);
    const Double cost = Double(uiSad) + Double(modeBits) * sqrtLambdaForFirstPass;

    updateCandList(uiMode, cost, UInt(numModesForFullRD), uiRdModeList, candCostList);
  }

  (void)puIdx;
  if (m_fastUdiUseMpm)
  {
    const Int numCand = (uniquePredCount >= 0) ? uniquePredCount : Int(NUM_MOST_PROBABLE_MODES);
    for (Int j = 0; j < numCand; ++j)
    {
      Bool      included = false;
      const Int mpmMode  = mpm[j];
      for (Int i = 0; i < numModesForFullRD; ++i)
      {
        included |= (mpmMode == Int(uiRdModeList[i]));
      }
      if (!included)
      {
        uiRdModeList[numModesForFullRD++] = UInt(mpmMode);
      }
    }
  }

  return numModesForFullRD;
}

void IntraSearch::intraCodingTUBlock(Picture&          pic,
                                     const Slice&      slice,
                                     ComponentID       compID,
                                     const Area&       tuLumaArea,
                                     UInt              trDepthForCbfCtx,
                                     bool              useTransformSkip,
                                     CPelBuf           origBlk,
                                     PelBuf            recoBlk,
                                     const CodingUnit& activeCandCU,
                                     TCoeff*           coeffOut,
                                     bool&             cbfOut,
                                     Distortion&       distOut,
                                     Int               default0Save1Load2)
{
  const Bool        bIsLuma      = isLuma(compID);
  const ChannelType chType       = toChannelType(compID);
  const Int         bitDepth     = slice.sps.bitDepths.recon[chType];
  const Size        tuSize(origBlk.width, origBlk.height);
  const UInt        log2TrSize   = static_cast<UInt>(g_aucConvertToBit[tuSize.width]) + 2u;
  const UInt        chFinalMode  = bIsLuma ? activeCandCU.puAtLuma(tuLumaArea.pos()).lumaIntraMode
                                           : activeCandCU.resolvedChromaDir();

  PelBuf predBuf(m_scratchPred.data(), tuSize.width, tuSize);
  PelBuf resiBuf(m_scratchResi.data(), tuSize.width, tuSize);

  if (default0Save1Load2 != 2)
  {
    const Bool bUseFilteredPredictions = shouldFilterIntraReferences(
      compID, chFinalMode, tuSize.width, tuSize.height, pic.chromaFormat, slice.sps.intraSmoothingDisabled);

    initIntraPattern(pic, slice, compID, tuLumaArea, activeCandCU.ctuRsAddr, bUseFilteredPredictions, activeCandCU);

    const UInt    roiWidth  = (tuSize.width << 1) + 1;
    const UInt    roiHeight = (tuSize.height << 1) + 1;
    const CPelBuf refBuf((bUseFilteredPredictions ? m_filteredRef : m_unfilteredRef).data(), roiWidth, roiWidth, roiHeight);
    predictIntra(refBuf, predBuf, chFinalMode, chType, bitDepth, true);

    if (default0Save1Load2 == 1)
    {
      for (UInt y = 0; y < tuSize.height; ++y)
      {
        std::memcpy(m_sharedPredTransformSkip[compID].data() + y * tuSize.width, predBuf.row(y), tuSize.width * sizeof(Pel));
      }
    }
  }
  else
  {
    for (UInt y = 0; y < tuSize.height; ++y)
    {
      std::memcpy(predBuf.row(y), m_sharedPredTransformSkip[compID].data() + y * tuSize.width, tuSize.width * sizeof(Pel));
    }
  }

  computeResidual(origBlk, predBuf, resiBuf);

  if (useTransformSkip ? m_trQuant.useRDOQTS() : m_trQuant.useRDOQ())
  {
    const COEFF_SCAN_TYPE scanType = deriveIntraScanType(tuSize.width, compID, Int(chFinalMode));
    CABACWriter(m_cabacRd.goOn).estBit(m_trQuant.m_pcEstBitsSbac, Int(tuSize.width), Int(tuSize.height), chType, scanType);
  }

  const QpParam cQP(activeCandCU.qp,
                    chType,
                    slice.sps.qpBDOffset[chType],
                    isChroma(compID) ? slice.pps.chromaQpOffset[compID] : 0,
                    pic.chromaFormat);

  m_trQuant.selectLambda(compID);

  TuQuantParams quantParams;
  quantParams.compID                  = compID;
  quantParams.log2TrSize              = log2TrSize;
  quantParams.scalingListType         = getScalingListType(MODE_INTRA, compID);
  quantParams.channelBitDepth         = bitDepth;
  quantParams.maxLog2TrDynamicRange   = slice.sps.maxLog2TrDynamicRange[chType];
  quantParams.isIntraSlice            = slice.isIntra();
  quantParams.isIntraCu               = true;
  quantParams.useTransformSkip        = useTransformSkip;
  quantParams.useDst                  = isLuma(compID);
  quantParams.isTransquantBypass      = false;
  quantParams.rotateResidual          = slice.sps.transformSkipRotation && (tuSize.width == 4 && tuSize.height == 4);
  quantParams.extendedPrecision       = slice.sps.extendedPrecision;
  quantParams.signDataHiding          = slice.pps.signDataHidingEnabled;
  quantParams.persistentRiceAdaptation = slice.sps.persistentRiceAdaptation;
  quantParams.golombRiceStatsIdx      = (isChroma(compID) ? 2u : 0u) + (useTransformSkip ? 1u : 0u);
  quantParams.useRootCbfCtx           = false;
  quantParams.qtCbfCtx                = isChroma(compID) ? trDepthForCbfCtx : (trDepthForCbfCtx == 0u ? 1u : 0u);
  getTUEntropyCodingParameters(quantParams.codingParameters, tuSize.width, tuSize.height, compID,
                               deriveIntraScanType(tuSize.width, compID, Int(chFinalMode)),
                               slice.sps.transformSkipContext && useTransformSkip);

  TCoeff         uiAbsSum = 0;
  const CoeffBuf coefficients(coeffOut, tuSize.width, tuSize);
  m_trQuant.forwardBlock(quantParams, resiBuf, coefficients, uiAbsSum, cQP);
  cbfOut = (uiAbsSum > 0);

  if (uiAbsSum > 0)
  {
    m_trQuant.inverseBlock(quantParams, resiBuf, coefficients, cQP);
  }
  else
  {
    zeroTuBlock(coefficients, resiBuf);
  }

  PelBuf recPicBuf = pic.recBuf(compID).subBuf(lumaToComponent420(tuLumaArea, compID));
  reconstructTuBlock(predBuf, resiBuf, recoBlk, recPicBuf, bitDepth);

  distOut += m_rdCost.calcDistPart(bitDepth, recoBlk, origBlk, compID);
}

void IntraSearch::recurIntraCodingLumaQT(Picture&              pic,
                                         const Slice&          slice,
                                         const PelStorage&     orig,
                                         Distortion&           ruiDistY,
                                         Bool                  bCheckFirst,
                                         Double&               dRDCost,
                                         CuCandidate&          cand,
                                         const Area&           nodeArea,
                                         UInt                  trDepth,
                                         UInt                  puIdx,
                                         const Int             lumaPred[NUM_MOST_PROBABLE_MODES],
                                         std::vector<RQTNode>& outSubtree)
{
  const UInt cuDepth     = cand.cu.cuDepth;
  const UInt fullDepth   = cuDepth + trDepth;
  const UInt log2TrSize  = static_cast<UInt>(g_aucConvertToBit[nodeArea.width]) + 2u;
  const UInt cuMinTuLog2 = quadtreeTULog2MinSizeInCU(cand.cu, slice);
  Bool       bCheckFull  = (log2TrSize <= slice.sps.quadtreeTULog2MaxSize);
  Bool       bCheckSplit = (log2TrSize > cuMinTuLog2);

  const UInt maxTuSize    = slice.sps.quadtreeTULog2MaxSize;
  const Bool isIntraSlice = slice.isIntra();
  Bool noSplitIntraMaxTuSize = bCheckFull;
  if (m_rdPenalty && !isIntraSlice)
  {
    noSplitIntraMaxTuSize = (log2TrSize <= std::min<UInt>(maxTuSize, 4u));
    if (m_rdPenalty == 2u)
    {
      bCheckFull = (log2TrSize <= std::min<UInt>(maxTuSize, 4u));
    }
  }
  if (bCheckFirst && noSplitIntraMaxTuSize)
  {
    bCheckSplit = false;
  }

  Double     dSingleCost        = MAX_DOUBLE;
  Distortion uiSingleDistLuma   = 0;
  UInt       uiSingleCbfLuma    = 0;
  Int        bestModeId         = 0;
  Bool       checkTransformSkip = slice.pps.useTransformSkip &&
                                  (nodeArea.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
  if (m_trQuant.useTransformSkipFast())
  {
    checkTransformSkip &= (cand.cu.partSize == SIZE_NxN);
  }

  const UInt relX         = static_cast<UInt>(nodeArea.x - cand.cu.lumaArea.x);
  const UInt relY         = static_cast<UInt>(nodeArea.y - cand.cu.lumaArea.y);
  const Area relLumaArea(static_cast<Int>(relX), static_cast<Int>(relY), nodeArea.width, nodeArea.height);
  const Size tuSize       = nodeArea.size();
  const UInt coeffOffsetY = zOrderInCtu4x4(relX, relY) * 16u;
  const bool splitSignaled = isCandidateRqtSplitSignaled(
    static_cast<uint8_t>(trDepth), log2TrSize, cand.cu.partSize,
    slice.sps.quadtreeTULog2MinSize, slice.sps.quadtreeTULog2MaxSize, cuMinTuLog2);

  Int singleLumaPuIdx = -1;
  if (cand.cu.partSize == SIZE_2Nx2N)
  {
    if (relX == 0u && relY == 0u)
    {
      singleLumaPuIdx = 0;
    }
  }
  else
  {
    const Position puPos = cand.cu.pus[puIdx].lumaArea.pos();
    if (trDepth > 0u && nodeArea.x == puPos.x && nodeArea.y == puPos.y)
    {
      singleLumaPuIdx = Int(puIdx);
    }
  }

  const auto estimateLumaBits = [&](const std::vector<RQTNode>& nodes) -> UInt
  {
    CodingUnit subCu        = cand.cu;
    subCu.rqt.nodes         = nodes;
    const IntraCoeffSource coeffs = makeCandCoeffSource(cand);
    return CABACWriter(m_cabacRd.goOn).estimateIntraSubtreeBits(
      subCu, slice, true, false, relX == 0u && relY == 0u, singleLumaPuIdx, lumaPred, coeffs);
  };

  RQTNode             singleLeaf;
  std::vector<TCoeff> bestSingleCoeff;
  std::vector<Pel>    bestSingleReco;

  TCoeff* const candCoeffPtr = cand.coeffs[COMPONENT_Y].data() + coeffOffsetY;
  const CPelBuf origBlk      = orig.subPlaneBuf(COMPONENT_Y, relLumaArea);
  PelBuf        tempRecoBlk(m_scratchReco.data(), tuSize.width, tuSize);

  const auto snapshotBestSingleLeaf = [&]()
  {
    const size_t tuPixels = tuSize.area();
    bestSingleCoeff.assign(candCoeffPtr, candCoeffPtr + tuPixels);
    bestSingleReco.resize(tuPixels);
    PelBuf(bestSingleReco.data(), ptrdiff_t(tuSize.width), tuSize).copyFrom(tempRecoBlk);
  };

  const auto restoreBestSingleLeaf = [&](bool updatePicRec)
  {
    const size_t tuPixels = tuSize.area();
    std::memcpy(candCoeffPtr, bestSingleCoeff.data(), tuPixels * sizeof(TCoeff));
    if (updatePicRec)
    {
      const CPelBuf savedView(bestSingleReco.data(), ptrdiff_t(tuSize.width), tuSize);
      pic.recBuf(COMPONENT_Y).subBuf(nodeArea).copyFrom(savedView);
    }
  };

  if (bCheckFull)
  {
    singleLeaf.lumaArea                   = nodeArea;
    singleLeaf.parentIdx                  = -1;
    singleLeaf.trDepth                    = static_cast<uint8_t>(trDepth);
    singleLeaf.isSplit                    = false;
    singleLeaf.splitSignaled              = splitSignaled;
    singleLeaf.tb[COMPONENT_Y].present    = true;
    singleLeaf.tb[COMPONENT_Y].tbSize     = tuSize;
    singleLeaf.tb[COMPONENT_Y].coeffOffset = coeffOffsetY;

    if (checkTransformSkip)
    {
      storeCabac(fullDepth, CI_QT_TRAFO_ROOT);

      for (Int modeId = 0; modeId < 2; ++modeId)
      {
        const Int  default0Save1Load2 = (modeId == 0) ? 1 : 2;
        Distortion singleDistTmpLuma  = 0;
        bool       leafCbfTmp         = false;

        intraCodingTUBlock(pic, slice, COMPONENT_Y, nodeArea, trDepth, (modeId != 0),
                           origBlk, tempRecoBlk, cand.cu, candCoeffPtr, leafCbfTmp,
                           singleDistTmpLuma, default0Save1Load2);

        const UInt singleCbfTmpLuma              = leafCbfTmp ? 1u : 0u;
        singleLeaf.tb[COMPONENT_Y].cbf           = leafCbfTmp;
        singleLeaf.tb[COMPONENT_Y].transformSkip = (modeId != 0);

        Double singleCostTmp = 0.0;
        if (modeId == 1 && singleCbfTmpLuma == 0)
        {
          singleCostTmp = MAX_DOUBLE;
        }
        else
        {
          const UInt uiSingleBits = estimateLumaBits({ singleLeaf });
          singleCostTmp           = m_rdCost.calcRdCost(uiSingleBits, singleDistTmpLuma);
        }

        if (singleCostTmp < dSingleCost)
        {
          dSingleCost      = singleCostTmp;
          uiSingleDistLuma = singleDistTmpLuma;
          uiSingleCbfLuma  = singleCbfTmpLuma;
          bestModeId       = modeId;
          if (modeId == 0 || bCheckSplit)
          {
            snapshotBestSingleLeaf();
          }
          if (bestModeId == 0)
          {
            storeCabac(fullDepth, CI_TEMP_BEST);
          }
        }

        if (modeId == 0)
        {
          loadCabac(fullDepth, CI_QT_TRAFO_ROOT);
        }
      }

      singleLeaf.tb[COMPONENT_Y].cbf           = (uiSingleCbfLuma != 0);
      singleLeaf.tb[COMPONENT_Y].transformSkip = (bestModeId != 0);

      if (bestModeId == 0)
      {
        if (!bCheckSplit)
        {
          restoreBestSingleLeaf(true);
        }
        loadCabac(fullDepth, CI_TEMP_BEST);
      }
    }
    else
    {
      if (bCheckSplit)
      {
        storeCabac(fullDepth, CI_QT_TRAFO_ROOT);
      }

      bool leafCbfTmp = false;
      intraCodingTUBlock(pic, slice, COMPONENT_Y, nodeArea, trDepth, false,
                         origBlk, tempRecoBlk, cand.cu, candCoeffPtr, leafCbfTmp, uiSingleDistLuma, 0);

      uiSingleCbfLuma                          = leafCbfTmp ? 1u : 0u;
      singleLeaf.tb[COMPONENT_Y].cbf           = leafCbfTmp;
      singleLeaf.tb[COMPONENT_Y].transformSkip = false;

      if (bCheckSplit)
      {
        snapshotBestSingleLeaf();
      }

      UInt uiSingleBits = estimateLumaBits({ singleLeaf });
      if (m_rdPenalty && (log2TrSize == 5u) && !isIntraSlice)
      {
        uiSingleBits *= 4u;
      }
      dSingleCost = m_rdCost.calcRdCost(uiSingleBits, uiSingleDistLuma);
    }
  }

  if (bCheckSplit)
  {
    if (bCheckFull)
    {
      storeCabac(fullDepth, CI_QT_TRAFO_TEST);
      loadCabac(fullDepth, CI_QT_TRAFO_ROOT);
    }
    else
    {
      storeCabac(fullDepth, CI_QT_TRAFO_ROOT);
    }

    Double               dSplitCost      = 0.0;
    Distortion           uiSplitDistLuma = 0;
    std::vector<RQTNode> childTrees[4];
    const Int            hw = static_cast<Int>(nodeArea.width >> 1);
    const Int            hh = static_cast<Int>(nodeArea.height >> 1);
    const Area           childAreas[4] = {
      Area(nodeArea.x,      nodeArea.y,      static_cast<uint32_t>(hw), static_cast<uint32_t>(hh)),
      Area(nodeArea.x + hw, nodeArea.y,      static_cast<uint32_t>(hw), static_cast<uint32_t>(hh)),
      Area(nodeArea.x,      nodeArea.y + hh, static_cast<uint32_t>(hw), static_cast<uint32_t>(hh)),
      Area(nodeArea.x + hw, nodeArea.y + hh, static_cast<uint32_t>(hw), static_cast<uint32_t>(hh))
    };

    for (UInt q = 0; q < 4u; ++q)
    {
      recurIntraCodingLumaQT(pic, slice, orig, uiSplitDistLuma, bCheckFirst, dSplitCost,
                             cand, childAreas[q], trDepth + 1u, puIdx, lumaPred, childTrees[q]);
    }

    std::vector<RQTNode> splitNodes;
    {
      RQTNode splitRoot;
      splitRoot.lumaArea      = nodeArea;
      splitRoot.parentIdx     = -1;
      splitRoot.trDepth       = static_cast<uint8_t>(trDepth);
      splitRoot.isSplit       = true;
      splitRoot.splitSignaled = splitSignaled;
      splitNodes.push_back(splitRoot);
      for (UInt childQ = 0; childQ < 4u; ++childQ)
      {
        int16_t rootIdx = -1;
        appendSubtreeNodes(childTrees[childQ], 0, splitNodes, rootIdx);
        splitNodes[0].childIdx[childQ] = rootIdx;
      }
    }

    loadCabac(fullDepth, CI_QT_TRAFO_ROOT);
    const UInt uiSplitBits = estimateLumaBits(splitNodes);
    dSplitCost             = m_rdCost.calcRdCost(uiSplitBits, uiSplitDistLuma);

    if (dSplitCost < dSingleCost)
    {
      ruiDistY  += uiSplitDistLuma;
      dRDCost   += dSplitCost;
      outSubtree = std::move(splitNodes);
      return;
    }

    loadCabac(fullDepth, CI_QT_TRAFO_TEST);
    restoreBestSingleLeaf(true);
  }

  outSubtree.clear();
  outSubtree.push_back(singleLeaf);
  ruiDistY += uiSingleDistLuma;
  dRDCost  += dSingleCost;
}

void IntraSearch::recurIntraChromaCodingQT(Picture&          pic,
                                           const Slice&      slice,
                                           const PelStorage& orig,
                                           PelStorage&       reco,
                                           Distortion&       ruiDist,
                                           CuCandidate&      cand,
                                           Int               nodeIdx)
{
  RQTNode& node = cand.cu.rqt.nodes[static_cast<size_t>(nodeIdx)];
  if (!node.tb[COMPONENT_Cb].present)
  {
    assert(node.isSplit && "4:2:0 chroma node without present slot must be split");
    for (UInt q = 0; q < 4u; ++q)
    {
      recurIntraChromaCodingQT(pic, slice, orig, reco, ruiDist, cand, node.childIdx[q]);
    }
    return;
  }

  const UInt cuDepth        = cand.cu.cuDepth;
  const UInt fullDepth      = cuDepth + node.trDepth + (node.isSplit ? 1u : 0u);
  const UInt trDepthCbfCtx  = node.trDepth + (node.isSplit ? 1u : 0u);
  const Area relLumaArea(node.lumaArea.x - cand.cu.lumaArea.x,
                         node.lumaArea.y - cand.cu.lumaArea.y,
                         node.lumaArea.width,
                         node.lumaArea.height);
  const Size chromaSize = node.tb[COMPONENT_Cb].tbSize;
  const UInt numComps   = getNumberValidComponents(pic.chromaFormat);

  Bool checkTransformSkip = slice.pps.useTransformSkip &&
                            (chromaSize.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
  if (m_trQuant.useTransformSkipFast())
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
          nbLumaSkip += cand.cu.rqt.nodes[static_cast<size_t>(childIdx)].tb[COMPONENT_Y].transformSkip ? 1 : 0;
        }
      }
      else
      {
        nbLumaSkip += node.tb[COMPONENT_Y].transformSkip ? 1 : 0;
      }
      checkTransformSkip &= (nbLumaSkip > 0);
    }
  }

  const Int totalModesToTest = checkTransformSkip ? 2 : 1;
  for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
  {
    const ComponentID   compID = ComponentID(ch);
    TransformBlockSlot& slot   = cand.cu.rqt.nodes[static_cast<size_t>(nodeIdx)].tb[compID];
    TCoeff* const       candCoeff = cand.coeffs[compID].data() + slot.coeffOffset;
    const CPelBuf       origBlk   = orig.subPlaneBuf(compID, relLumaArea);
    PelBuf              recoBlk   = reco.subPlaneBuf(compID, relLumaArea);

    storeCabac(fullDepth, CI_QT_TRAFO_ROOT);

    Double              dSingleCost           = MAX_DOUBLE;
    Int                 bestModeId            = 0;
    Distortion          singleDistC           = 0;
    bool                singleCbfC            = false;
    bool                bestTransformSkipMode = false;
    std::vector<TCoeff> bestCoeff;
    std::vector<Pel>    bestReco;

    for (Int tsMode = 0; tsMode < totalModesToTest; ++tsMode)
    {
      const Int  currModeId         = tsMode + 1;
      const Bool isOneMode          = (totalModesToTest == 1);
      const Bool isLastMode         = (currModeId == totalModesToTest);
      const Int  default0Save1Load2 = isOneMode ? 0 : ((tsMode == 0) ? 1 : 2);

      Distortion singleDistCTmp = 0;
      bool       leafCbfTmp     = false;
      intraCodingTUBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, (tsMode != 0),
                         origBlk, recoBlk, cand.cu, candCoeff, leafCbfTmp, singleDistCTmp, default0Save1Load2);

      slot.cbf           = leafCbfTmp;
      slot.transformSkip = (tsMode != 0);

      Double singleCostTmp = 0.0;
      if ((tsMode == 1) && !leafCbfTmp)
      {
        singleCostTmp = MAX_DOUBLE;
      }
      else if (!isOneMode)
      {
        const UInt bitsTmp = CABACWriter(m_cabacRd.goOn).estimateIntraChromaBlockBits(
          cand.cu, compID, slot.cbf, slot.transformSkip,
          CCoeffBuf(candCoeff, ptrdiff_t(chromaSize.width), chromaSize), slice, 0u);
        singleCostTmp = m_rdCost.calcRdCost(bitsTmp, singleDistCTmp);
      }

      if (singleCostTmp < dSingleCost)
      {
        dSingleCost           = singleCostTmp;
        singleDistC           = singleDistCTmp;
        bestTransformSkipMode = (tsMode != 0);
        bestModeId            = currModeId;
        singleCbfC            = leafCbfTmp;

        if (!isOneMode && !isLastMode)
        {
          const size_t pixels = chromaSize.area();
          bestCoeff.assign(candCoeff, candCoeff + pixels);
          bestReco.resize(pixels);
          PelBuf(bestReco.data(), ptrdiff_t(chromaSize.width), chromaSize).copyFrom(recoBlk);
          storeCabac(fullDepth, CI_TEMP_BEST);
        }
      }

      if (!isOneMode && !isLastMode)
      {
        loadCabac(fullDepth, CI_QT_TRAFO_ROOT);
      }
    }

    if (bestModeId < totalModesToTest)
    {
      const size_t pixels = chromaSize.area();
      std::memcpy(candCoeff, bestCoeff.data(), pixels * sizeof(TCoeff));
      const CPelBuf savedView(bestReco.data(), ptrdiff_t(chromaSize.width), chromaSize);
      recoBlk.copyFrom(savedView);
      pic.recBuf(compID).subBuf(lumaToComponent420(node.lumaArea, compID)).copyFrom(savedView);

      slot.cbf           = singleCbfC;
      slot.transformSkip = bestTransformSkipMode;
      loadCabac(fullDepth, CI_TEMP_BEST);
    }

    ruiDist += singleDistC;
  }
}

void IntraSearch::estIntraPredLumaQT(Picture&          pic,
                                     const Slice&      slice,
                                     const PelStorage& orig,
                                     PelStorage&       reco,
                                     CuCandidate&      cand)
{
  const UInt cuDepth       = cand.cu.cuDepth;
  const UInt uiInitTrDepth = (cand.cu.partSize == SIZE_2Nx2N) ? 0u : 1u;
  const UInt uiNumPU       = cand.cu.numPUs;
  Distortion uiOverallDistY = 0;

  const Double sqrtLambdaForFirstPass = m_rdCost.getSqrtLambda();

  std::vector<RQTNode> bestPuTrees[4];
  for (UInt puIdx = 0; puIdx < uiNumPU; ++puIdx)
  {
    const Area& puArea = cand.cu.pus[puIdx].lumaArea;
    const Area  relPuArea(puArea.x - cand.cu.lumaArea.x,
                          puArea.y - cand.cu.lumaArea.y,
                          puArea.width,
                          puArea.height);
    const Size  puSize        = puArea.size();
    const UInt  puCoeffOffset = zOrderInCtu4x4(static_cast<UInt>(relPuArea.x), static_cast<UInt>(relPuArea.y)) * 16u;
    const CPelBuf origPu      = orig.subPlaneBuf(COMPONENT_Y, relPuArea);

    Int lumaPred[NUM_MOST_PROBABLE_MODES] = { -1, -1, -1 };
    {
      std::array<int32_t, 3> modelMpm{};
      deriveIntraLumaMPM(pic.pcs, puArea.pos(), cand.cu.sliceStartCtuTsAddr, cand.cu.tileIdx, &cand.cu, modelMpm);
      for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
      {
        lumaPred[i] = modelMpm[i];
      }
    }

    UInt      uiRdModeList[FAST_UDI_MAX_RDMODE_NUM];
    const Int numModesForFullRD = selectLumaRoughModes(
      pic, slice, puArea, origPu, puIdx, sqrtLambdaForFirstPass, cand, uiRdModeList);

    UInt                uiBestPUMode  = 0;
    Distortion          uiBestPUDistY = 0;
    Double              dBestPUCost   = MAX_DOUBLE;
    std::vector<TCoeff> bestPuCoeffs(puSize.area(), 0);
    std::vector<Pel>    bestPuReco(puSize.area(), 0);

    const auto commitBestLumaMode = [&](UInt mode, Distortion dist, Double cost, const std::vector<RQTNode>& tree)
    {
      uiBestPUMode       = mode;
      uiBestPUDistY      = dist;
      dBestPUCost        = cost;
      bestPuTrees[puIdx] = tree;

      const TCoeff* puCoeffBase = cand.coeffs[COMPONENT_Y].data() + puCoeffOffset;
      std::memcpy(bestPuCoeffs.data(), puCoeffBase, puSize.area() * sizeof(TCoeff));

      const CPelBuf srcRec = pic.recBuf(COMPONENT_Y).subBuf(puArea);
      PelBuf(bestPuReco.data(), ptrdiff_t(puSize.width), puSize).copyFrom(srcRec);
    };

    for (Int uiMode = 0; uiMode < numModesForFullRD; ++uiMode)
    {
      const UInt uiOrgMode             = uiRdModeList[uiMode];
      cand.cu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(uiOrgMode);
      loadCabac(cuDepth, CI_CURR_BEST);

      Distortion           uiPUDistY = 0;
      Double               dPUCost   = 0.0;
      std::vector<RQTNode> trialTree;
      recurIntraCodingLumaQT(pic, slice, orig, uiPUDistY, true, dPUCost, cand,
                             puArea, uiInitTrDepth, puIdx, lumaPred, trialTree);

      if (dPUCost < dBestPUCost)
      {
        commitBestLumaMode(uiOrgMode, uiPUDistY, dPUCost, trialTree);
      }
    }

    {
      cand.cu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(uiBestPUMode);
      loadCabac(cuDepth, CI_CURR_BEST);

      Distortion           uiPUDistY = 0;
      Double               dPUCost   = 0.0;
      std::vector<RQTNode> trialTree;
      recurIntraCodingLumaQT(pic, slice, orig, uiPUDistY, false, dPUCost, cand,
                             puArea, uiInitTrDepth, puIdx, lumaPred, trialTree);

      if (dPUCost < dBestPUCost)
      {
        commitBestLumaMode(uiBestPUMode, uiPUDistY, dPUCost, trialTree);
      }
    }

    uiOverallDistY += uiBestPUDistY;
    cand.cu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(uiBestPUMode);
    std::memcpy(cand.coeffs[COMPONENT_Y].data() + puCoeffOffset, bestPuCoeffs.data(), puSize.area() * sizeof(TCoeff));

    const CPelBuf savedPuReco(bestPuReco.data(), ptrdiff_t(puSize.width), puSize);
    reco.subPlaneBuf(COMPONENT_Y, relPuArea).copyFrom(savedPuReco);
    pic.recBuf(COMPONENT_Y).subBuf(puArea).copyFrom(savedPuReco);
  }

  cand.cu.rqt.nodes.clear();
  if (cand.cu.partSize == SIZE_2Nx2N)
  {
    cand.cu.rqt.nodes = std::move(bestPuTrees[0]);
  }
  else
  {
    RQTNode root;
    root.lumaArea      = cand.cu.lumaArea;
    root.parentIdx     = -1;
    root.trDepth       = 0;
    root.isSplit       = true;
    root.splitSignaled = false;
    cand.cu.rqt.nodes.push_back(root);
    for (UInt q = 0; q < 4u; ++q)
    {
      int16_t rootIdx = -1;
      appendSubtreeNodes(bestPuTrees[q], 0, cand.cu.rqt.nodes, rootIdx);
      cand.cu.rqt.nodes[0].childIdx[q] = rootIdx;
    }
  }
  initChromaSlots420(cand);

  loadCabac(cuDepth, CI_CURR_BEST);
  cand.totalDist = uiOverallDistY;
}

void IntraSearch::estIntraPredChromaQT(Picture&          pic,
                                       const Slice&      slice,
                                       const PelStorage& orig,
                                       PelStorage&       reco,
                                       CuCandidate&      cand)
{
  const UInt cuDepth        = cand.cu.cuDepth;
  const UInt numComps       = getNumberValidComponents(pic.chromaFormat);
  const Size chromaCuSize   = lumaToChroma420(cand.cu.lumaArea.size());
  const Area relCuArea(0, 0, cand.cu.lumaArea.width, cand.cu.lumaArea.height);

  UInt uiModeList[NUM_CHROMA_MODE];
  getAllowedChromaDirs(cand.cu.pus[0].lumaIntraMode, uiModeList);

  struct ChromaSlotState
  {
    bool cbPresent = false;
    bool cbCbf     = false;
    bool cbTs      = false;
    bool crPresent = false;
    bool crCbf     = false;
    bool crTs      = false;
  };
  const auto captureChromaSlots = [&]() -> std::vector<ChromaSlotState>
  {
    std::vector<ChromaSlotState> state(cand.cu.rqt.nodes.size());
    for (size_t i = 0; i < cand.cu.rqt.nodes.size(); ++i)
    {
      const RQTNode& n = cand.cu.rqt.nodes[i];
      state[i] = { n.tb[COMPONENT_Cb].present, n.tb[COMPONENT_Cb].cbf, n.tb[COMPONENT_Cb].transformSkip,
                   n.tb[COMPONENT_Cr].present, n.tb[COMPONENT_Cr].cbf, n.tb[COMPONENT_Cr].transformSkip };
    }
    return state;
  };
  const auto restoreChromaSlots = [&](const std::vector<ChromaSlotState>& state)
  {
    for (size_t i = 0; i < cand.cu.rqt.nodes.size(); ++i)
    {
      RQTNode& n = cand.cu.rqt.nodes[i];
      if (state[i].cbPresent)
      {
        n.tb[COMPONENT_Cb].cbf           = state[i].cbCbf;
        n.tb[COMPONENT_Cb].transformSkip = state[i].cbTs;
      }
      if (state[i].crPresent)
      {
        n.tb[COMPONENT_Cr].cbf           = state[i].crCbf;
        n.tb[COMPONENT_Cr].transformSkip = state[i].crTs;
      }
    }
  };

  UInt                               uiBestMode = 0;
  Distortion                         uiBestDist = 0;
  Double                             dBestCost  = MAX_DOUBLE;
  std::vector<ChromaSlotState>       bestChromaSlots;
  std::array<std::vector<TCoeff>, 2> bestChromaCoeffs;
  std::array<std::vector<Pel>, 2>    bestChromaReco;

  for (Int uiMode = 0; uiMode < NUM_CHROMA_MODE; ++uiMode)
  {
    loadCabac(cuDepth, CI_CURR_BEST);

    Distortion uiDist       = 0;
    cand.cu.chromaIntraMode = static_cast<uint8_t>(uiModeList[uiMode]);
    recurIntraChromaCodingQT(pic, slice, orig, reco, uiDist, cand, 0);

    if (slice.pps.useTransformSkip)
    {
      loadCabac(cuDepth, CI_CURR_BEST);
    }

    const Int        dummyPred[NUM_MOST_PROBABLE_MODES] = {};
    const UInt       uiBits = CABACWriter(m_cabacRd.goOn).estimateIntraSubtreeBits(
      cand.cu, slice, false, true, true, -1, dummyPred, makeCandCoeffSource(cand));
    const Double     dCost  = m_rdCost.calcRdCost(uiBits, uiDist);

    if (dCost < dBestCost)
    {
      dBestCost       = dCost;
      uiBestDist      = uiDist;
      uiBestMode      = uiModeList[uiMode];
      bestChromaSlots = captureChromaSlots();

      for (UInt c = COMPONENT_Cb; c < numComps; ++c)
      {
        const ComponentID compID = ComponentID(c);
        bestChromaCoeffs[c - COMPONENT_Cb] = cand.coeffs[compID];
        bestChromaReco[c - COMPONENT_Cb].resize(chromaCuSize.area());
        PelBuf(bestChromaReco[c - COMPONENT_Cb].data(), ptrdiff_t(chromaCuSize.width), chromaCuSize)
          .copyFrom(reco.subPlaneBuf(compID, relCuArea));
      }
    }
  }

  cand.cu.chromaIntraMode = static_cast<uint8_t>(uiBestMode);
  restoreChromaSlots(bestChromaSlots);

  for (UInt c = COMPONENT_Cb; c < numComps; ++c)
  {
    const ComponentID compID = ComponentID(c);
    cand.coeffs[compID]      = bestChromaCoeffs[c - COMPONENT_Cb];
    const CPelBuf savedView(bestChromaReco[c - COMPONENT_Cb].data(), ptrdiff_t(chromaCuSize.width), chromaCuSize);
    reco.subPlaneBuf(compID, relCuArea).copyFrom(savedView);
    pic.recBuf(compID).subBuf(lumaToComponent420(cand.cu.lumaArea, compID)).copyFrom(savedView);
  }

  cand.totalDist += uiBestDist;
  loadCabac(cuDepth, CI_CURR_BEST);
}
