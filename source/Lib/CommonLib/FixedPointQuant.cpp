/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "FixedPointQuant.h"

#include "BenchCounters.h"
#include "ChromaFormat.h"
#include "ContextModelling.h"
#include "Contexts.h"
#include "Rom.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace
{

constexpr int32_t kEPRateQ15    = 32768;
constexpr int64_t kMaxRdoqCost  = std::numeric_limits<int64_t>::max() / 4;

struct IntCoeffGroupRDStats
{
  Int     iNNZbeforePos0       = 0;
  int64_t codedLevelAndDist    = 0;
  int64_t uncodedDist          = 0;
  int64_t sigCost              = 0;
  int64_t sigCost0             = 0;
};

inline int64_t rateToCost(int32_t rateQ15, uint64_t lamPerBit)
{
  assert(rateQ15 >= 0);
  return static_cast<int64_t>((static_cast<uint64_t>(rateQ15) * lamPerBit + 16384ull) >> 15);
}

inline int64_t errToDistCost(int64_t err, Int qBits8)
{
  const int64_t absErrQ8 = (err >= 0 ? err : -err) >> qBits8;
  return absErrQ8 * absErrQ8;
}

inline int32_t getICRateInt(const StaticRateTable& rateTable,
                            UInt                  uiAbsLevel,
                            UShort                ui16CtxNumOne,
                            UShort                ui16CtxNumAbs,
                            UInt                  uiAbsGoRice,
                            UInt                  c1Idx,
                            UInt                  c2Idx,
                            Bool                  useLimitedPrefixLength,
                            Int                   maxLog2TrDynamicRange)
{
  int32_t    iRate     = kEPRateQ15;
  const UInt baseLevel = (c1Idx < C1FLAG_NUMBER) ? (2u + (c2Idx < C2FLAG_NUMBER ? 1u : 0u)) : 1u;

  if (uiAbsLevel >= baseLevel)
  {
    UInt symbol = uiAbsLevel - baseLevel;
    UInt length = 0;
    if (symbol < (COEF_REMAIN_BIN_REDUCTION << uiAbsGoRice))
    {
      length = symbol >> uiAbsGoRice;
      iRate += static_cast<int32_t>(length + 1u + uiAbsGoRice) << 15;
    }
    else if (useLimitedPrefixLength)
    {
      const UInt maximumPrefixLength = static_cast<UInt>(32 - (COEF_REMAIN_BIN_REDUCTION + maxLog2TrDynamicRange));
      UInt       prefixLength        = 0;
      const UInt suffix              = (symbol >> uiAbsGoRice) - COEF_REMAIN_BIN_REDUCTION;

      while ((prefixLength < maximumPrefixLength) && (suffix > ((2u << prefixLength) - 2u)))
      {
        ++prefixLength;
      }

      const UInt suffixLength = (prefixLength == maximumPrefixLength)
                                  ? static_cast<UInt>(maxLog2TrDynamicRange - static_cast<Int>(uiAbsGoRice))
                                  : (prefixLength + 1u);
      iRate += static_cast<int32_t>(COEF_REMAIN_BIN_REDUCTION + prefixLength + suffixLength + uiAbsGoRice) << 15;
    }
    else
    {
      length = uiAbsGoRice;
      symbol = symbol - (COEF_REMAIN_BIN_REDUCTION << uiAbsGoRice);
      while (symbol >= (1u << length))
      {
        symbol -= (1u << (length++));
      }
      iRate += static_cast<int32_t>(COEF_REMAIN_BIN_REDUCTION + length + 1u - uiAbsGoRice + length) << 15;
    }

    if (c1Idx < C1FLAG_NUMBER)
    {
      iRate += rateTable.greaterOneBits[ui16CtxNumOne][1];
      if (c2Idx < C2FLAG_NUMBER)
      {
        iRate += rateTable.levelAbsBits[ui16CtxNumAbs][1];
      }
    }
  }
  else if (uiAbsLevel == 1u)
  {
    iRate += rateTable.greaterOneBits[ui16CtxNumOne][0];
  }
  else if (uiAbsLevel == 2u)
  {
    iRate += rateTable.greaterOneBits[ui16CtxNumOne][1];
    iRate += rateTable.levelAbsBits[ui16CtxNumAbs][0];
  }
  else
  {
    iRate = 0;
  }

  return iRate;
}

inline UInt getCodedLevelInt(const StaticRateTable& rateTable,
                             uint64_t              lamPerBit,
                             int64_t&              codedCost,
                             int64_t               codedCost0,
                             int64_t&              codedCostSig,
                             int64_t               levelDouble,
                             UInt                  maxAbsLevel,
                             UShort                ctxNumSig,
                             UShort                ctxNumOne,
                             UShort                ctxNumAbs,
                             UInt                  absGoRice,
                             UInt                  c1Idx,
                             UInt                  c2Idx,
                             Int                   iQBits,
                             Int                   qBits8,
                             Bool                  bLast,
                             Bool                  useLimitedPrefixLength,
                             Int                   maxLog2TrDynamicRange)
{
  int64_t currCostSig  = 0;
  UInt    bestAbsLevel = 0;

  if (!bLast && maxAbsLevel < 3u)
  {
    codedCostSig = rateToCost(rateTable.sigFlagBits[ctxNumSig][0], lamPerBit);
    codedCost    = codedCost0 + codedCostSig;
    if (maxAbsLevel == 0u)
    {
      return bestAbsLevel;
    }
  }
  else
  {
    codedCost = kMaxRdoqCost;
  }

  if (!bLast)
  {
    currCostSig = rateToCost(rateTable.sigFlagBits[ctxNumSig][1], lamPerBit);
  }

  const UInt minAbsLevel = (maxAbsLevel > 1u) ? (maxAbsLevel - 1u) : 1u;
  for (Int absLevel = static_cast<Int>(maxAbsLevel); absLevel >= static_cast<Int>(minAbsLevel); --absLevel)
  {
    const int64_t err      = levelDouble - (static_cast<int64_t>(absLevel) << iQBits);
    const int32_t icRate   = getICRateInt(rateTable, static_cast<UInt>(absLevel), ctxNumOne, ctxNumAbs,
                                          absGoRice, c1Idx, c2Idx, useLimitedPrefixLength, maxLog2TrDynamicRange);
    const int64_t currCost = errToDistCost(err, qBits8) + rateToCost(icRate, lamPerBit) + currCostSig;
    if (currCost < codedCost)
    {
      bestAbsLevel = static_cast<UInt>(absLevel);
      codedCost    = currCost;
      codedCostSig = currCostSig;
    }
  }

  return bestAbsLevel;
}

inline int64_t getRateLastCost(const StaticRateTable& rateTable,
                               uint64_t              lamPerBit,
                               UInt                  sizeIdx,
                               UInt                  posX,
                               UInt                  posY,
                               ChannelType           chType)
{
  const UInt    ctxX   = g_uiGroupIdx[posX];
  const UInt    ctxY   = g_uiGroupIdx[posY];
  int32_t       rate   = rateTable.lastXBits[sizeIdx][chType][ctxX] + rateTable.lastYBits[sizeIdx][chType][ctxY];
  if (ctxX > 3u)
  {
    rate += kEPRateQ15 * static_cast<int32_t>((ctxX - 2u) >> 1);
  }
  if (ctxY > 3u)
  {
    rate += kEPRateQ15 * static_cast<int32_t>((ctxY - 2u) >> 1);
  }
  return rateToCost(rate, lamPerBit);
}

} // namespace

void StaticRateTable::initForIntraQp(Int qp)
{
  assert(qp >= 0 && qp <= 51);
  Ctx ctx;
  ctx.init(I_SLICE, qp);

  for (UInt ctxInc = 0; ctxInc < (NUM_QT_CBF_CTX_SETS * NUM_QT_CBF_CTX_PER_SET); ++ctxInc)
  {
    const BinProbModel& model  = ctx[ContextSetCfg::QtCbf(static_cast<uint16_t>(ctxInc))];
    blockCbpBits[ctxInc][0]    = model.getEntropyBits(0);
    blockCbpBits[ctxInc][1]    = model.getEntropyBits(1);
  }

  for (UInt ch = 0; ch < MAX_NUM_CHANNEL_TYPE; ++ch)
  {
    for (UInt ctxIdx = 0; ctxIdx < NUM_SIG_CG_FLAG_CTX; ++ctxIdx)
    {
      const BinProbModel& model           = ctx[ContextSetCfg::SigCoeffGroup(static_cast<uint16_t>(ch * NUM_SIG_CG_FLAG_CTX + ctxIdx))];
      sigCoeffGroupBits[ch][ctxIdx][0]    = model.getEntropyBits(0);
      sigCoeffGroupBits[ch][ctxIdx][1]    = model.getEntropyBits(1);
    }
  }

  for (UInt ctxIdx = 0; ctxIdx < kNumSigFlagCtx; ++ctxIdx)
  {
    const BinProbModel& model = ctx[ContextSetCfg::SigFlag(static_cast<uint16_t>(ctxIdx))];
    sigFlagBits[ctxIdx][0]    = model.getEntropyBits(0);
    sigFlagBits[ctxIdx][1]    = model.getEntropyBits(1);
  }

  for (UInt sizeIdx = 0; sizeIdx < kNumTuSizeLevels; ++sizeIdx)
  {
    const Int width  = 1 << (sizeIdx + 2u);
    const Int height = width;
    for (UInt ch = 0; ch < MAX_NUM_CHANNEL_TYPE; ++ch)
    {
      const ComponentID   comp           = (ch == CHANNEL_TYPE_LUMA) ? COMPONENT_Y : COMPONENT_Cb;
      Int                 bitsX          = 0;
      Int                 bitsY          = 0;
      Int                 blkSizeOffsetX = 0;
      Int                 blkSizeOffsetY = 0;
      Int                 shiftX         = 0;
      Int                 shiftY         = 0;
      getLastSignificantContextParameters(comp, width, height, blkSizeOffsetX, blkSizeOffsetY, shiftX, shiftY);

      const BinProbModel* pCtxX = &ctx[ContextSetCfg::CtxLastX(static_cast<uint16_t>(ch * NUM_CTX_LAST_FLAG_XY))];
      const BinProbModel* pCtxY = &ctx[ContextSetCfg::CtxLastY(static_cast<uint16_t>(ch * NUM_CTX_LAST_FLAG_XY))];

      Int groupIdx = 0;
      for (groupIdx = 0; groupIdx < Int(g_uiGroupIdx[width - 1]); ++groupIdx)
      {
        const Int ctxOffset               = blkSizeOffsetX + (groupIdx >> shiftX);
        lastXBits[sizeIdx][ch][groupIdx]  = bitsX + pCtxX[ctxOffset].getEntropyBits(0);
        bitsX                            += pCtxX[ctxOffset].getEntropyBits(1);
      }
      lastXBits[sizeIdx][ch][groupIdx] = bitsX;

      for (groupIdx = 0; groupIdx < Int(g_uiGroupIdx[height - 1]); ++groupIdx)
      {
        const Int ctxOffset               = blkSizeOffsetY + (groupIdx >> shiftY);
        lastYBits[sizeIdx][ch][groupIdx]  = bitsY + pCtxY[ctxOffset].getEntropyBits(0);
        bitsY                            += pCtxY[ctxOffset].getEntropyBits(1);
      }
      lastYBits[sizeIdx][ch][groupIdx] = bitsY;
    }
  }

  for (UInt ctxIdx = 0; ctxIdx < NUM_ONE_FLAG_CTX; ++ctxIdx)
  {
    const BinProbModel& model  = ctx[ContextSetCfg::OneFlag(static_cast<uint16_t>(ctxIdx))];
    greaterOneBits[ctxIdx][0]  = model.getEntropyBits(0);
    greaterOneBits[ctxIdx][1]  = model.getEntropyBits(1);
  }

  for (UInt ctxIdx = 0; ctxIdx < NUM_ABS_FLAG_CTX; ++ctxIdx)
  {
    const BinProbModel& model = ctx[ContextSetCfg::AbsFlag(static_cast<uint16_t>(ctxIdx))];
    levelAbsBits[ctxIdx][0]   = model.getEntropyBits(0);
    levelAbsBits[ctxIdx][1]   = model.getEntropyBits(1);
  }

  // Header bin costs in Q15: 4 frozen offline anchors at QP {22, 27, 32, 37} (#31) plus
  // probability-extrapolated outer anchors at QP {12, 45} clamped to p0 in [0.01, 0.99] (#46).
  // Keep the original CBF prices for legacy quantIntRdoq and unobserved contexts.
  quantCbpBits = blockCbpBits;
  static constexpr int32_t prices[12][6][2] = {
    { {  43378,  24108 }, {  33359,  32185 }, {  29047,  36807 }, {  19149,  51974 }, {  14874,  61908 }, {   8748,  84063 } }, // splitFlagBits[0]
    { {  84167,   8727 }, {  58900,  16037 }, {  50005,  20164 }, {  43513,  24019 }, {  37827,  28199 }, {  29949,  35766 } }, // splitFlagBits[1]
    { {  97030,   6497 }, {  88540,   7888 }, {  84806,   8599 }, {  80271,   9558 }, {  77477,  10207 }, {  73325,  11265 } }, // splitFlagBits[2]
    { {  18645,  52999 }, {  35113,  30534 }, {  46158,  22345 }, {  55370,  17540 }, {  64400,  13985 }, {  83810,   8800 } }, // partSizeBits
    { {  39722,  26707 }, {  45443,  22783 }, {  48586,  20937 }, {  51673,  19300 }, {  54876,  17764 }, {  60500,  15405 } }, // intraLumaPredModeBits
    { {  18293,  53736 }, {  11514,  72409 }, {   8458,  85520 }, {   6125,  99637 }, {   4826, 110270 }, {   2819, 134700 } }, // intraChromaPredModeBits
    { { 120285,   3866 }, {  67709,  12897 }, {  54030,  18155 }, {  46627,  22065 }, {  37997,  28060 }, {  26811,  39585 } }, // blockCbpBits[0]
    { { 217706,    475 }, { 112402,   4602 }, {  76410,  10468 }, {  60855,  15269 }, {  48888,  20769 }, {  34427,  31165 } }, // blockCbpBits[1]
    { {  52614,  18833 }, {  31748,  33811 }, {  23986,  43562 }, {  19582,  51120 }, {  15935,  59151 }, {  10630,  75763 } }, // blockCbpBits[5]
    { { 217706,    475 }, {  56917,  16862 }, {  23469,  44356 }, {  31192,  34398 }, {  24485,  42817 }, {  15410,  60488 } }, // blockCbpBits[6]
    { {  11619,  72031 }, {   9871,  78897 }, {   9021,  82745 }, {   8353,  86057 }, {   6973,  93920 }, {   4846, 110081 } }, // transformSkipBits[0]
    { {   6646,  96032 }, {   4164, 116920 }, {   2970, 132305 }, {   2099, 148271 }, {   1180, 175057 }, {    475, 217706 } }, // transformSkipBits[1]
  };
  static constexpr Int kQpAnchors[6] = { 12, 22, 27, 32, 37, 45 };
  const Int clampedQp = std::clamp(qp, kQpAnchors[0], kQpAnchors[5]);
  Int lo = 0;
  while (lo < 4 && clampedQp > kQpAnchors[lo + 1])
  {
    ++lo;
  }
  const Int span   = kQpAnchors[lo + 1] - kQpAnchors[lo];
  const Int weight = clampedQp - kQpAnchors[lo];
  const Int half   = span >> 1;
  for (Int bin = 0; bin < 2; ++bin)
  {
    auto cost = [&](Int row)
    {
      return ((span - weight) * prices[row][lo][bin] + weight * prices[row][lo + 1][bin] + half) / span;
    };
    splitFlagBits[0][bin]         = cost(0);
    splitFlagBits[1][bin]         = cost(1);
    splitFlagBits[2][bin]         = cost(2);
    partSizeBits[bin]             = cost(3);
    intraLumaPredModeBits[bin]    = cost(4);
    intraChromaPredModeBits[bin]  = cost(5);
    blockCbpBits[0][bin]          = cost(6);
    blockCbpBits[1][bin]          = cost(7);
    blockCbpBits[5][bin]          = cost(8);
    blockCbpBits[6][bin]          = cost(9);
    transformSkipBits[0][bin]     = cost(10);
    transformSkipBits[1][bin]     = cost(11);
  }

  for (UInt ctxIdx = 0; ctxIdx < NUM_TRANS_SUBDIV_FLAG_CTX; ++ctxIdx)
  {
    const BinProbModel& model      = ctx[ContextSetCfg::TransSubdivFlag(static_cast<uint16_t>(ctxIdx))];
    transSubdivFlagBits[ctxIdx][0] = model.getEntropyBits(0);
    transSubdivFlagBits[ctxIdx][1] = model.getEntropyBits(1);
  }

  {
    const BinProbModel& saoMergeModel = ctx[ContextSetCfg::SaoMerge(0)];
    saoMergeBits[0]                   = saoMergeModel.getEntropyBits(0);
    saoMergeBits[1]                   = saoMergeModel.getEntropyBits(1);

    const BinProbModel& saoTypeModel = ctx[ContextSetCfg::SaoTypeIdx(0)];
    saoTypeIdxBits[0]                = saoTypeModel.getEntropyBits(0);
    saoTypeIdxBits[1]                = saoTypeModel.getEntropyBits(1);
  }
}

void quantIntRdoq(const TuQuantParams&  params,
                      const StaticRateTable& rateTable,
                      CCoeffBuf             source,
                      CoeffBuf              destination,
                      TCoeff&               uiAbsSum,
                      const QpParam&        cQP)
{
  const ComponentID compID      = params.compID;
  const TCoeff*     plSrcCoeff  = source.buf;
  TCoeff*           piDstCoeff  = destination.buf;
  const UInt        uiWidth     = source.width;
  const UInt        uiHeight    = source.height;
  const ChannelType channelType = toChannelType(compID);
  const UInt        uiLog2TrSize = params.log2TrSize;
  const UInt        sizeIdx      = uiLog2TrSize - 2u;

  assert(compID < MAX_NUM_COMPONENT);
  assert(uiWidth == uiHeight && sizeIdx < StaticRateTable::kNumTuSizeLevels);

  const Bool extendedPrecision     = params.extendedPrecision;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;
  const Int  channelBitDepth       = params.channelBitDepth;

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (params.useTransformSkip && extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Int    iQBits          = QUANT_SHIFT + cQP.per + iTransformShift;
  const Int    qBits8          = iQBits - 8;
  const Int    qScale          = g_quantScales[cQP.rem];
  const Int64  halfStep        = Int64(1) << (iQBits - 1);
  const UInt   uiMaxNumCoeff   = uiWidth * uiHeight;
  const UInt   uiLog2BlkWidth  = g_aucConvertToBit[uiWidth] + 2u;
  const UInt   uiLog2BlkHeight = g_aucConvertToBit[uiHeight] + 2u;

  const TUEntropyCodingParameters& codingParameters = params.codingParameters;
  uiAbsSum                                          = 0;

  // Step A: Fast pre-scan to bail out cleanly on all-zero TUs before scratch init or RDOQ.
  Int iLastScanPos = -1;
  for (Int scanPos = static_cast<Int>(uiMaxNumCoeff) - 1; scanPos >= 0; --scanPos)
  {
    const UInt  blkPos   = codingParameters.scan[scanPos];
    const Int64 tmpLevel = Int64(std::abs(plSrcCoeff[blkPos])) * qScale;
    if (tmpLevel >= halfStep)
    {
      iLastScanPos = scanPos;
      break;
    }
  }

  if (iLastScanPos < 0)
  {
    std::memset(piDstCoeff, 0, sizeof(TCoeff) * uiMaxNumCoeff);
    return;
  }

  EDABK_BENCH_INC_RDOQ();

  std::memset(piDstCoeff, 0, sizeof(TCoeff) * uiMaxNumCoeff);

  const uint64_t lamPerBit = FixedPointQuantConst::kRdoqLambdaPerBit[static_cast<size_t>(cQP.rem)];
  const TCoeff   entropyCodingMinimum = -(1 << maxLog2TrDynamicRange);
  const TCoeff   entropyCodingMaximum = (1 << maxLog2TrDynamicRange) - 1;

  int64_t costCoeff[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int64_t costSig[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int64_t costCoeff0[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int32_t rateIncUp[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int32_t rateIncDown[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int32_t sigRateDelta[MAX_TU_SIZE * MAX_TU_SIZE]{};
  TCoeff  deltaU[MAX_TU_SIZE * MAX_TU_SIZE]{};

  int64_t costCoeffGroupSig[MLS_GRP_NUM]{};
  UInt    uiSigCoeffGroupFlag[MLS_GRP_NUM]{};

  const UInt uiCGSize       = 1u << MLS_CG_SIZE;
  const Int  iCGLastScanPos = iLastScanPos >> MLS_CG_SIZE;
  UInt       uiCtxSet       = getContextSetIndex(compID, static_cast<UInt>(iLastScanPos >> MLS_CG_SIZE), false);
  UInt       c1             = 1u;
  UInt       c2             = 0u;
  UInt       c1Idx          = 0u;
  UInt       c2Idx          = 0u;
  UInt       uiGoRiceParam  = 0u;
  int64_t    blockUncodedCost = 0;
  int64_t    baseCost         = 0;

  const UInt significanceMapContextOffset = getSignificanceMapContextOffset(compID);
  const Int64 maxLevelCap =
    static_cast<Int64>(std::numeric_limits<Intermediate_Int>::max()) - halfStep;

  // Step B: Reverse CG loop starting at iCGLastScanPos (trailing zeros > iLastScanPos cancel out cleanly).
  for (Int iCGScanPos = iCGLastScanPos; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    const UInt uiCGPosY   = uiCGBlkPos / codingParameters.widthInGroups;
    const UInt uiCGPosX   = uiCGBlkPos - (uiCGPosY * codingParameters.widthInGroups);

    IntCoeffGroupRDStats rdStats;
    const Int patternSigCtx = calcPatternSigCtx(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                codingParameters.widthInGroups, codingParameters.heightInGroups);

    const Int startInCG = (iCGScanPos == iCGLastScanPos) ? (iLastScanPos & static_cast<Int>(uiCGSize - 1u))
                                                         : static_cast<Int>(uiCGSize - 1u);

    for (Int iScanPosinCG = startInCG; iScanPosinCG >= 0; --iScanPosinCG)
    {
      const Int  iScanPos = iCGScanPos * static_cast<Int>(uiCGSize) + iScanPosinCG;
      const UInt uiBlkPos = codingParameters.scan[iScanPos];

      const Int64 tmpLevel     = Int64(std::abs(plSrcCoeff[uiBlkPos])) * qScale;
      const int64_t levelDouble = static_cast<int64_t>(std::min<Int64>(tmpLevel, maxLevelCap));
      const UInt  uiMaxAbsLevel =
        std::min<UInt>(static_cast<UInt>(entropyCodingMaximum), static_cast<UInt>((levelDouble + halfStep) >> iQBits));

      costCoeff0[iScanPos] = errToDistCost(levelDouble, qBits8);
      blockUncodedCost    += costCoeff0[iScanPos];

      const UShort uiOneCtx = static_cast<UShort>((NUM_ONE_FLAG_CTX_PER_SET * uiCtxSet) + c1);
      const UShort uiAbsCtx = static_cast<UShort>((NUM_ABS_FLAG_CTX_PER_SET * uiCtxSet) + c2);

      UInt uiLevel = 0;
      if (iScanPos == iLastScanPos)
      {
        uiLevel = getCodedLevelInt(rateTable, lamPerBit, costCoeff[iScanPos], costCoeff0[iScanPos], costSig[iScanPos],
                                   levelDouble, uiMaxAbsLevel, static_cast<UShort>(significanceMapContextOffset),
                                   uiOneCtx, uiAbsCtx, uiGoRiceParam, c1Idx, c2Idx, iQBits, qBits8, true,
                                   extendedPrecision, maxLog2TrDynamicRange);
      }
      else
      {
        const UShort uiCtxSig = static_cast<UShort>(
          significanceMapContextOffset + getSigCtxInc(patternSigCtx, codingParameters, iScanPos,
                                                      static_cast<Int>(uiLog2BlkWidth),
                                                      static_cast<Int>(uiLog2BlkHeight), channelType));
        uiLevel = getCodedLevelInt(rateTable, lamPerBit, costCoeff[iScanPos], costCoeff0[iScanPos], costSig[iScanPos],
                                   levelDouble, uiMaxAbsLevel, uiCtxSig, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                   c1Idx, c2Idx, iQBits, qBits8, false, extendedPrecision, maxLog2TrDynamicRange);
        sigRateDelta[uiBlkPos] = rateTable.sigFlagBits[uiCtxSig][1] - rateTable.sigFlagBits[uiCtxSig][0];
      }

      deltaU[uiBlkPos] = TCoeff((levelDouble - (static_cast<int64_t>(uiLevel) << iQBits)) >> qBits8);

      if (uiLevel > 0u)
      {
        const int32_t rateNow = getICRateInt(rateTable, uiLevel, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                             c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange);
        rateIncUp[uiBlkPos]   = getICRateInt(rateTable, uiLevel + 1u, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                             c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange) - rateNow;
        rateIncDown[uiBlkPos] = getICRateInt(rateTable, uiLevel - 1u, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                             c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange) - rateNow;
      }
      else
      {
        rateIncUp[uiBlkPos] = rateTable.greaterOneBits[uiOneCtx][0];
      }

      piDstCoeff[uiBlkPos] = static_cast<TCoeff>(uiLevel);
      baseCost            += costCoeff[iScanPos];

      const UInt baseLevel = (c1Idx < C1FLAG_NUMBER) ? (2u + (c2Idx < C2FLAG_NUMBER ? 1u : 0u)) : 1u;
      if (uiLevel >= baseLevel && uiLevel > (3u * (1u << uiGoRiceParam)))
      {
        uiGoRiceParam = std::min<UInt>(uiGoRiceParam + 1u, 4u);
      }
      if (uiLevel >= 1u)
      {
        ++c1Idx;
      }
      if (uiLevel > 1u)
      {
        c1 = 0u;
        c2 += (c2 < 2u) ? 1u : 0u;
        ++c2Idx;
      }
      else if (c1 < 3u && c1 > 0u && uiLevel != 0u)
      {
        ++c1;
      }

      if ((iScanPos % static_cast<Int>(uiCGSize) == 0) && (iScanPos > 0))
      {
        uiCtxSet      = getContextSetIndex(compID, static_cast<UInt>(iScanPos - 1) >> MLS_CG_SIZE, (c1 == 0u));
        c1            = 1u;
        c2            = 0u;
        c1Idx         = 0u;
        c2Idx         = 0u;
        uiGoRiceParam = 0u;
      }

      rdStats.sigCost += costSig[iScanPos];
      if (iScanPosinCG == 0)
      {
        rdStats.sigCost0 = costSig[iScanPos];
      }
      if (piDstCoeff[uiBlkPos] != 0)
      {
        uiSigCoeffGroupFlag[uiCGBlkPos] = 1u;
        rdStats.codedLevelAndDist += costCoeff[iScanPos] - costSig[iScanPos];
        rdStats.uncodedDist       += costCoeff0[iScanPos];
        if (iScanPosinCG != 0)
        {
          ++rdStats.iNNZbeforePos0;
        }
      }
    }

    if (iCGScanPos != 0)
    {
      if (uiSigCoeffGroupFlag[uiCGBlkPos] == 0u)
      {
        const UInt uiCtxSig = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                      codingParameters.widthInGroups, codingParameters.heightInGroups);
        const int64_t cgCost0 = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][0], lamPerBit);
        baseCost += cgCost0 - rdStats.sigCost;
        costCoeffGroupSig[iCGScanPos] = cgCost0;
      }
      else if (iCGScanPos < iCGLastScanPos)
      {
        if (rdStats.iNNZbeforePos0 == 0)
        {
          baseCost        -= rdStats.sigCost0;
          rdStats.sigCost -= rdStats.sigCost0;
        }
        int64_t       costZeroCG = baseCost;
        const UInt    uiCtxSig   = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                          codingParameters.widthInGroups, codingParameters.heightInGroups);
        const int64_t cgCost1    = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][1], lamPerBit);
        const int64_t cgCost0    = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][0], lamPerBit);

        baseCost   += cgCost1;
        costZeroCG += cgCost0;
        costCoeffGroupSig[iCGScanPos] = cgCost1;

        costZeroCG += rdStats.uncodedDist;
        costZeroCG -= rdStats.codedLevelAndDist;
        costZeroCG -= rdStats.sigCost;

        if (costZeroCG < baseCost)
        {
          uiSigCoeffGroupFlag[uiCGBlkPos] = 0u;
          baseCost                        = costZeroCG;
          costCoeffGroupSig[iCGScanPos]   = cgCost0;
          for (Int iScanPosinCG = static_cast<Int>(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
          {
            const Int  iScanPos = iCGScanPos * static_cast<Int>(uiCGSize) + iScanPosinCG;
            const UInt uiBlkPos = codingParameters.scan[iScanPos];
            if (piDstCoeff[uiBlkPos] != 0)
            {
              piDstCoeff[uiBlkPos] = 0;
              costCoeff[iScanPos]  = costCoeff0[iScanPos];
              costSig[iScanPos]    = 0;
            }
          }
        }
      }
    }
    else
    {
      uiSigCoeffGroupFlag[uiCGBlkPos] = 1u;
    }
  }

  // Step C: Optimal Last Position & CBF=0 check.
  const UInt ctxCbf = params.qtCbfCtx + getCBFContextOffset(compID);
  int64_t    bestCost       = blockUncodedCost + rateToCost(rateTable.quantCbpBits[ctxCbf][0], lamPerBit);
  baseCost                 += rateToCost(rateTable.quantCbpBits[ctxCbf][1], lamPerBit);
  Int        iBestLastIdxP1 = 0;

  Bool bFoundLast = false;
  for (Int iCGScanPos = iCGLastScanPos; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    baseCost -= costCoeffGroupSig[iCGScanPos];
    if (uiSigCoeffGroupFlag[uiCGBlkPos] != 0u)
    {
      for (Int iScanPosinCG = static_cast<Int>(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
      {
        const Int iScanPos = iCGScanPos * static_cast<Int>(uiCGSize) + iScanPosinCG;
        if (iScanPos > iLastScanPos)
        {
          continue;
        }
        const UInt uiBlkPos = codingParameters.scan[iScanPos];
        if (piDstCoeff[uiBlkPos] != 0)
        {
          const UInt    uiPosY = uiBlkPos >> uiLog2BlkWidth;
          const UInt    uiPosX = uiBlkPos - (uiPosY << uiLog2BlkWidth);
          const int64_t costLast = (codingParameters.scanType == SCAN_VER)
                                     ? getRateLastCost(rateTable, lamPerBit, sizeIdx, uiPosY, uiPosX, channelType)
                                     : getRateLastCost(rateTable, lamPerBit, sizeIdx, uiPosX, uiPosY, channelType);
          const int64_t totalCost = baseCost + costLast - costSig[iScanPos];

          if (totalCost < bestCost)
          {
            iBestLastIdxP1 = iScanPos + 1;
            bestCost       = totalCost;
          }
          if (piDstCoeff[uiBlkPos] > 1)
          {
            bFoundLast = true;
            break;
          }
          baseCost -= costCoeff[iScanPos];
          baseCost += costCoeff0[iScanPos];
        }
        else
        {
          baseCost -= costSig[iScanPos];
        }
      }
      if (bFoundLast)
      {
        break;
      }
    }
  }

  for (Int scanPos = 0; scanPos < iBestLastIdxP1; ++scanPos)
  {
    const UInt   blkPos = codingParameters.scan[scanPos];
    const TCoeff level  = piDstCoeff[blkPos];
    uiAbsSum += level;
    piDstCoeff[blkPos] = (plSrcCoeff[blkPos] < 0) ? -level : level;
  }

  for (Int scanPos = iBestLastIdxP1; scanPos <= iLastScanPos; ++scanPos)
  {
    piDstCoeff[codingParameters.scan[scanPos]] = 0;
  }

  // Step D: Integer RDOQ Sign Data Hiding.
  if (params.signDataHiding && uiAbsSum >= 2)
  {
    const int64_t rdFactor = FixedPointQuantConst::kSdhRdFactor[static_cast<size_t>(cQP.rem)];
    Int           lastCG   = -1;

    for (Int subSet = static_cast<Int>(uiMaxNumCoeff - 1u) >> MLS_CG_SIZE; subSet >= 0; --subSet)
    {
      const Int subPos         = subSet << MLS_CG_SIZE;
      Int       firstNZPosInCG = static_cast<Int>(uiCGSize);
      Int       lastNZPosInCG  = -1;
      Int       absSum         = 0;

      for (Int n = static_cast<Int>(uiCGSize) - 1; n >= 0; --n)
      {
        if (piDstCoeff[codingParameters.scan[n + subPos]] != 0)
        {
          lastNZPosInCG = n;
          break;
        }
      }

      for (Int n = 0; n < static_cast<Int>(uiCGSize); ++n)
      {
        if (piDstCoeff[codingParameters.scan[n + subPos]] != 0)
        {
          firstNZPosInCG = n;
          break;
        }
      }

      for (Int n = firstNZPosInCG; n <= lastNZPosInCG; ++n)
      {
        absSum += static_cast<Int>(piDstCoeff[codingParameters.scan[n + subPos]]);
      }

      if (lastNZPosInCG >= 0 && lastCG == -1)
      {
        lastCG = 1;
      }

      if (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD)
      {
        const UInt signbit = (piDstCoeff[codingParameters.scan[subPos + firstNZPosInCG]] > 0) ? 0u : 1u;
        if (signbit != static_cast<UInt>(absSum & 0x1))
        {
          int64_t minCostInc  = std::numeric_limits<int64_t>::max();
          int64_t curCost     = std::numeric_limits<int64_t>::max();
          Int     minPos      = -1;
          Int     finalChange = 0;
          Int     curChange   = 0;

          for (Int n = (lastCG == 1 ? lastNZPosInCG : static_cast<Int>(uiCGSize) - 1); n >= 0; --n)
          {
            const UInt uiBlkPos = codingParameters.scan[n + subPos];
            if (piDstCoeff[uiBlkPos] != 0)
            {
              const int64_t costUp = rdFactor * (-static_cast<int64_t>(deltaU[uiBlkPos])) + rateIncUp[uiBlkPos];
              int64_t       costDown =
                rdFactor * static_cast<int64_t>(deltaU[uiBlkPos]) + rateIncDown[uiBlkPos] -
                ((std::abs(piDstCoeff[uiBlkPos]) == 1) ? sigRateDelta[uiBlkPos] : 0);

              if (lastCG == 1 && lastNZPosInCG == n && std::abs(piDstCoeff[uiBlkPos]) == 1)
              {
                costDown -= (4 << 15);
              }

              if (costUp < costDown)
              {
                curCost   = costUp;
                curChange = 1;
              }
              else
              {
                curChange = -1;
                if (n == firstNZPosInCG && std::abs(piDstCoeff[uiBlkPos]) == 1)
                {
                  curCost = std::numeric_limits<int64_t>::max();
                }
                else
                {
                  curCost = costDown;
                }
              }
            }
            else
            {
              curCost = rdFactor * (-static_cast<int64_t>(std::abs(deltaU[uiBlkPos]))) + kEPRateQ15 +
                        rateIncUp[uiBlkPos] + sigRateDelta[uiBlkPos];
              curChange = 1;

              if (n < firstNZPosInCG)
              {
                const UInt thisSignBit = (plSrcCoeff[uiBlkPos] >= 0) ? 0u : 1u;
                if (thisSignBit != signbit)
                {
                  curCost = std::numeric_limits<int64_t>::max();
                }
              }
            }

            if (curCost < minCostInc)
            {
              minCostInc  = curCost;
              finalChange = curChange;
              minPos      = static_cast<Int>(uiBlkPos);
            }
          }

          assert(minPos >= 0);
          if (piDstCoeff[minPos] == entropyCodingMaximum || piDstCoeff[minPos] == entropyCodingMinimum)
          {
            finalChange = -1;
          }

          if (plSrcCoeff[minPos] >= 0)
          {
            piDstCoeff[minPos] += finalChange;
          }
          else
          {
            piDstCoeff[minPos] -= finalChange;
          }
        }
      }

      if (lastCG == 1)
      {
        lastCG = 0;
      }
    }
  }
}

namespace
{

void signBitHidingHdqInt(TCoeff*                          piQCoef,
                         const TCoeff*                    plSrcCoeff,
                         const TCoeff*                    deltaU,
                         const TUEntropyCodingParameters& codingParameters,
                         Int                              maxLog2TrDynamicRange,
                         int64_t                          rdFactor,
                         TCoeff&                          ioAbsSum)
{
  const UInt   width                = codingParameters.widthInGroups << MLS_CG_LOG2_WIDTH;
  const UInt   height               = codingParameters.heightInGroups << MLS_CG_LOG2_HEIGHT;
  const UInt   groupSize            = 1u << MLS_CG_SIZE;
  const TCoeff entropyCodingMinimum = -(1 << maxLog2TrDynamicRange);
  const TCoeff entropyCodingMaximum = (1 << maxLog2TrDynamicRange) - 1;

  Int lastCG = -1;
  for (Int subSet = static_cast<Int>(width * height - 1u) >> MLS_CG_SIZE; subSet >= 0; --subSet)
  {
    const Int subPos         = subSet << MLS_CG_SIZE;
    Int       firstNZPosInCG = static_cast<Int>(groupSize);
    Int       lastNZPosInCG  = -1;
    Int       cgAbsSum       = 0;

    for (Int n = static_cast<Int>(groupSize) - 1; n >= 0; --n)
    {
      if (piQCoef[codingParameters.scan[n + subPos]] != 0)
      {
        lastNZPosInCG = n;
        break;
      }
    }

    for (Int n = 0; n < static_cast<Int>(groupSize); ++n)
    {
      if (piQCoef[codingParameters.scan[n + subPos]] != 0)
      {
        firstNZPosInCG = n;
        break;
      }
    }

    for (Int n = firstNZPosInCG; n <= lastNZPosInCG; ++n)
    {
      cgAbsSum += static_cast<Int>(piQCoef[codingParameters.scan[n + subPos]]);
    }

    if (lastNZPosInCG >= 0 && lastCG == -1)
    {
      lastCG = 1;
    }

    if (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD)
    {
      const UInt signbit = (piQCoef[codingParameters.scan[subPos + firstNZPosInCG]] > 0) ? 0u : 1u;
      if (signbit != static_cast<UInt>(cgAbsSum & 0x1))
      {
        int64_t curCost     = std::numeric_limits<int64_t>::max();
        int64_t minCostInc  = std::numeric_limits<int64_t>::max();
        Int     minPos      = -1;
        Int     finalChange = 0;
        Int     curChange   = 0;

        for (Int n = (lastCG == 1 ? lastNZPosInCG : static_cast<Int>(groupSize) - 1); n >= 0; --n)
        {
          const UInt blkPos = codingParameters.scan[n + subPos];
          if (piQCoef[blkPos] != 0)
          {
            const Int     absLvl   = std::abs(piQCoef[blkPos]);
            const int64_t costUp   = rdFactor * (-static_cast<int64_t>(deltaU[blkPos])) + kEPRateQ15;
            int64_t       costDown = rdFactor * static_cast<int64_t>(deltaU[blkPos]) -
                                     ((absLvl == 1) ? (2 * kEPRateQ15) : kEPRateQ15);
            if (lastCG == 1 && lastNZPosInCG == n && absLvl == 1)
            {
              costDown -= (4 * kEPRateQ15);
            }
            if (costUp < costDown)
            {
              curCost   = costUp;
              curChange = 1;
            }
            else
            {
              curChange = -1;
              curCost   = (n == firstNZPosInCG && absLvl == 1) ? std::numeric_limits<int64_t>::max() : costDown;
            }
          }
          else
          {
            curCost   = rdFactor * (-static_cast<int64_t>(std::abs(deltaU[blkPos]))) + (3 * kEPRateQ15);
            curChange = 1;
            if (n < firstNZPosInCG && (((plSrcCoeff[blkPos] >= 0) ? 0u : 1u) != signbit))
            {
              curCost = std::numeric_limits<int64_t>::max();
            }
          }

          if (curCost < minCostInc)
          {
            minCostInc  = curCost;
            finalChange = curChange;
            minPos      = static_cast<Int>(blkPos);
          }
        }

        assert(minPos >= 0);
        if (piQCoef[minPos] == entropyCodingMaximum || piQCoef[minPos] == entropyCodingMinimum)
        {
          finalChange = -1;
        }

        if (plSrcCoeff[minPos] >= 0)
        {
          piQCoef[minPos] += finalChange;
        }
        else
        {
          piQCoef[minPos] -= finalChange;
        }
        ioAbsSum += finalChange;
      }
    }

    if (lastCG == 1)
    {
      lastCG = 0;
    }
  }
}

} // namespace

void quantIntDzq(const TuQuantParams& params,
                 CCoeffBuf            source,
                 CoeffBuf             destination,
                 TCoeff&              uiAbsSum,
                 const QpParam&       cQP)
{
  const TCoeff* plSrcCoeff  = source.buf;
  TCoeff*       piDstCoeff  = destination.buf;
  const UInt    uiWidth     = source.width;
  const UInt    uiHeight    = source.height;
  const UInt    uiLog2TrSize = params.log2TrSize;
  const UInt    uiMaxNumCoeff = uiWidth * uiHeight;

  assert(params.compID < MAX_NUM_COMPONENT);
  assert(uiWidth == uiHeight && (uiLog2TrSize - 2u) < StaticRateTable::kNumTuSizeLevels);

  const Bool extendedPrecision     = params.extendedPrecision;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;
  const Int  channelBitDepth       = params.channelBitDepth;

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (params.useTransformSkip && extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Int    iQBits               = QUANT_SHIFT + cQP.per + iTransformShift;
  const Int    qScale               = g_quantScales[cQP.rem];
  const Int64  iAdd                 = Int64(171) << (iQBits - 9);
  const TCoeff entropyCodingMaximum = (1 << maxLog2TrDynamicRange) - 1;

  TCoeff absSum = 0;
  for (UInt pos = 0; pos < uiMaxNumCoeff; ++pos)
  {
    const TCoeff src      = plSrcCoeff[pos];
    const Int64  tmpLevel = Int64(std::abs(src)) * qScale;
    const Int64  quantMag = (tmpLevel + iAdd) >> iQBits;
    const TCoeff absLevel = (quantMag > entropyCodingMaximum) ? entropyCodingMaximum : static_cast<TCoeff>(quantMag);
    absSum += absLevel;
    piDstCoeff[pos] = (src < 0) ? -absLevel : absLevel;
  }
  uiAbsSum = absSum;
}

void quantIntParallelRdoq(const TuQuantParams&   params,
                          const StaticRateTable& rateTable,
                          CCoeffBuf              source,
                          CoeffBuf               destination,
                          TCoeff&                uiAbsSum,
                          const QpParam&         cQP)
{
  const ComponentID compID       = params.compID;
  const TCoeff*     plSrcCoeff   = source.buf;
  TCoeff*           piDstCoeff   = destination.buf;
  const UInt        uiWidth      = source.width;
  const UInt        uiHeight     = source.height;
  const ChannelType channelType  = toChannelType(compID);
  const UInt        uiLog2TrSize = params.log2TrSize;
  const UInt        sizeIdx      = uiLog2TrSize - 2u;

  assert(compID < MAX_NUM_COMPONENT);
  assert(uiWidth == uiHeight && sizeIdx < StaticRateTable::kNumTuSizeLevels);

  const Bool extendedPrecision     = params.extendedPrecision;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;
  const Int  channelBitDepth       = params.channelBitDepth;

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (params.useTransformSkip && extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Int    iQBits          = QUANT_SHIFT + cQP.per + iTransformShift;
  const Int    qBits8          = iQBits - 8;
  const Int    qScale          = g_quantScales[cQP.rem];
  const Int64  halfStep        = Int64(1) << (iQBits - 1);
  const UInt   uiMaxNumCoeff   = uiWidth * uiHeight;
  const UInt   uiLog2BlkWidth  = g_aucConvertToBit[uiWidth] + 2u;
  const UInt   uiLog2BlkHeight = g_aucConvertToBit[uiHeight] + 2u;
  const UInt   cgWidthShift    = uiLog2BlkWidth - MLS_CG_LOG2_WIDTH;

  const TUEntropyCodingParameters& codingParameters = params.codingParameters;
  uiAbsSum                                          = 0;

  // Step A: Fast all-zero pre-scan.
  Int iLastScanPos = -1;
  for (Int scanPos = static_cast<Int>(uiMaxNumCoeff) - 1; scanPos >= 0; --scanPos)
  {
    const UInt  blkPos   = codingParameters.scan[scanPos];
    const Int64 tmpLevel = Int64(std::abs(plSrcCoeff[blkPos])) * qScale;
    if (tmpLevel >= halfStep)
    {
      iLastScanPos = scanPos;
      break;
    }
  }

  if (iLastScanPos < 0)
  {
    std::memset(piDstCoeff, 0, sizeof(TCoeff) * uiMaxNumCoeff);
    return;
  }

  EDABK_BENCH_INC_RDOQ();
  std::memset(piDstCoeff, 0, sizeof(TCoeff) * uiMaxNumCoeff);

  const uint64_t lamPerBit            = FixedPointQuantConst::kRdoqLambdaPerBit[static_cast<size_t>(cQP.rem)];
  const TCoeff   entropyCodingMaximum = (1 << maxLog2TrDynamicRange) - 1;

  // Compact scratch: only deltaU is retained for HDQ-SDH (no rateIncUp/rateIncDown/sigRateDelta arrays).
  int64_t costCoeff[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int64_t costSig[MAX_TU_SIZE * MAX_TU_SIZE]{};
  int64_t costCoeff0[MAX_TU_SIZE * MAX_TU_SIZE]{};
  TCoeff  deltaU[MAX_TU_SIZE * MAX_TU_SIZE]{};

  int64_t costCoeffGroupSig[MLS_GRP_NUM]{};
  UInt    uiSigCoeffGroupFlag[MLS_GRP_NUM]{};

  const UInt uiCGSize       = 1u << MLS_CG_SIZE;
  const UInt cgMaskX        = codingParameters.widthInGroups - 1u;
  const Int  iCGLastScanPos = iLastScanPos >> MLS_CG_SIZE;
  bool       prevCgHadGt1   = false;
  int64_t    blockUncodedCost = 0;
  int64_t    baseCost         = 0;

  const UInt significanceMapContextOffset = getSignificanceMapContextOffset(compID);
  const Int64 maxLevelCap =
    static_cast<Int64>(std::numeric_limits<Intermediate_Int>::max()) - halfStep;

  const Int64 iDzAdd = Int64(171) << (iQBits - 9);

  // Step B: Parallel-within-CG 4x4 level selection via 3-stage combinational prefix context
  // (zero feedback from RDOQ uiLevel to c1/c2/c1Idx/c2Idx/goRice inside each 4x4 CG).
  for (Int iCGScanPos = iCGLastScanPos; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    const UInt uiCGPosY   = uiCGBlkPos >> cgWidthShift;
    const UInt uiCGPosX   = uiCGBlkPos & cgMaskX;

    const UInt uiCtxSet = getContextSetIndex(compID, static_cast<UInt>(iCGScanPos), prevCgHadGt1);

    IntCoeffGroupRDStats rdStats;
    const Int patternSigCtx = calcPatternSigCtx(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                codingParameters.widthInGroups, codingParameters.heightInGroups);

    const Int startInCG = (iCGScanPos == iCGLastScanPos) ? (iLastScanPos & static_cast<Int>(uiCGSize - 1u))
                                                         : static_cast<Int>(uiCGSize - 1u);

    // Stage 1: 16 coeffs in parallel — compute levelDouble and pre-quantized deadzone level.
    int64_t cgLevelDouble[16]{};
    UInt    cgPreLevel[16]{};
    for (Int iScanPosinCG = startInCG; iScanPosinCG >= 0; --iScanPosinCG)
    {
      const Int   iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;
      const UInt  uiBlkPos = codingParameters.scan[iScanPos];
      const Int64 tmpLevel = Int64(std::abs(plSrcCoeff[uiBlkPos])) * qScale;
      const int64_t ld     = static_cast<int64_t>(std::min<Int64>(tmpLevel, maxLevelCap));
      cgLevelDouble[iScanPosinCG] = ld;
      cgPreLevel[iScanPosinCG] =
        std::min<UInt>(static_cast<UInt>(entropyCodingMaximum), static_cast<UInt>((ld + iDzAdd) >> iQBits));
    }

    // Stage 2: 16-element combinational prefix scan driven strictly by cgPreLevel.
    uint8_t predC1[16]{};
    uint8_t predC2[16]{};
    uint8_t predC1Idx[16]{};
    uint8_t predC2Idx[16]{};
    uint8_t predGoRice[16]{};
    uint8_t pC1     = 1u;
    uint8_t pC2     = 0u;
    uint8_t pC1Idx  = 0u;
    uint8_t pC2Idx  = 0u;
    uint8_t pGoRice = 0u;
    for (Int iScanPosinCG = startInCG; iScanPosinCG >= 0; --iScanPosinCG)
    {
      predC1[iScanPosinCG]     = pC1;
      predC2[iScanPosinCG]     = pC2;
      predC1Idx[iScanPosinCG]  = pC1Idx;
      predC2Idx[iScanPosinCG]  = pC2Idx;
      predGoRice[iScanPosinCG] = pGoRice;

      const UInt pl        = cgPreLevel[iScanPosinCG];
      const UInt baseLevel = (pC1Idx < C1FLAG_NUMBER) ? (2u + (pC2Idx < C2FLAG_NUMBER ? 1u : 0u)) : 1u;
      if (pl >= baseLevel && pl > (3u * (1u << pGoRice)))
      {
        pGoRice = std::min<uint8_t>(static_cast<uint8_t>(pGoRice + 1u), 4u);
      }
      if (pl >= 1u)
      {
        ++pC1Idx;
      }
      if (pl > 1u)
      {
        pC1 = 0u;
        pC2 = static_cast<uint8_t>(pC2 + ((pC2 < 2u) ? 1u : 0u));
        ++pC2Idx;
      }
      else if (pC1 < 3u && pC1 > 0u && pl != 0u)
      {
        ++pC1;
      }
    }

    // Stage 3: 16 coeffs in parallel — evaluate RDOQ levels using predicted prefix contexts.
    bool cgHadGt1 = false;
    for (Int iScanPosinCG = startInCG; iScanPosinCG >= 0; --iScanPosinCG)
    {
      const Int     iScanPos      = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;
      const UInt    uiBlkPos      = codingParameters.scan[iScanPos];
      const int64_t levelDouble   = cgLevelDouble[iScanPosinCG];
      const UInt    uiMaxAbsLevel =
        std::min<UInt>(static_cast<UInt>(entropyCodingMaximum), static_cast<UInt>((levelDouble + halfStep) >> iQBits));

      costCoeff0[iScanPos] = errToDistCost(levelDouble, qBits8);
      blockUncodedCost    += costCoeff0[iScanPos];

      const UShort uiOneCtx = static_cast<UShort>((NUM_ONE_FLAG_CTX_PER_SET * uiCtxSet) + predC1[iScanPosinCG]);
      const UShort uiAbsCtx = static_cast<UShort>((NUM_ABS_FLAG_CTX_PER_SET * uiCtxSet) + predC2[iScanPosinCG]);
      const UShort uiCtxSig = (iScanPos == iLastScanPos)
                                ? static_cast<UShort>(significanceMapContextOffset)
                                : static_cast<UShort>(
                                    significanceMapContextOffset +
                                    getSigCtxInc(patternSigCtx, codingParameters, iScanPos,
                                                 static_cast<Int>(uiLog2BlkWidth),
                                                 static_cast<Int>(uiLog2BlkHeight), channelType));

      const UInt uiLevel = getCodedLevelInt(rateTable, lamPerBit, costCoeff[iScanPos], costCoeff0[iScanPos],
                                            costSig[iScanPos], levelDouble, uiMaxAbsLevel, uiCtxSig,
                                            uiOneCtx, uiAbsCtx, predGoRice[iScanPosinCG],
                                            predC1Idx[iScanPosinCG], predC2Idx[iScanPosinCG],
                                            iQBits, qBits8, (iScanPos == iLastScanPos),
                                            extendedPrecision, maxLog2TrDynamicRange);

      deltaU[uiBlkPos]     = TCoeff((levelDouble - (static_cast<int64_t>(uiLevel) << iQBits)) >> qBits8);
      piDstCoeff[uiBlkPos] = static_cast<TCoeff>(uiLevel);
      baseCost            += costCoeff[iScanPos];

      if (uiLevel > 1u)
      {
        cgHadGt1 = true;
      }

      rdStats.sigCost += costSig[iScanPos];
      if (iScanPosinCG == 0)
      {
        rdStats.sigCost0 = costSig[iScanPos];
      }
      if (uiLevel != 0u)
      {
        uiSigCoeffGroupFlag[uiCGBlkPos] = 1u;
        rdStats.codedLevelAndDist += costCoeff[iScanPos] - costSig[iScanPos];
        rdStats.uncodedDist       += costCoeff0[iScanPos];
        if (iScanPosinCG != 0)
        {
          ++rdStats.iNNZbeforePos0;
        }
      }
    }

    if (iCGScanPos != 0)
    {
      if (uiSigCoeffGroupFlag[uiCGBlkPos] == 0u)
      {
        const UInt    uiCtxSig = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                        codingParameters.widthInGroups, codingParameters.heightInGroups);
        const int64_t cgCost0  = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][0], lamPerBit);
        baseCost += cgCost0 - rdStats.sigCost;
        costCoeffGroupSig[iCGScanPos] = cgCost0;
      }
      else if (iCGScanPos < iCGLastScanPos)
      {
        if (rdStats.iNNZbeforePos0 == 0)
        {
          baseCost        -= rdStats.sigCost0;
          rdStats.sigCost -= rdStats.sigCost0;
        }
        int64_t       costZeroCG = baseCost;
        const UInt    uiCtxSig   = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                          codingParameters.widthInGroups, codingParameters.heightInGroups);
        const int64_t cgCost1    = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][1], lamPerBit);
        const int64_t cgCost0    = rateToCost(rateTable.sigCoeffGroupBits[channelType][uiCtxSig][0], lamPerBit);

        baseCost   += cgCost1;
        costZeroCG += cgCost0;
        costCoeffGroupSig[iCGScanPos] = cgCost1;

        costZeroCG += rdStats.uncodedDist;
        costZeroCG -= rdStats.codedLevelAndDist;
        costZeroCG -= rdStats.sigCost;

        if (costZeroCG < baseCost)
        {
          uiSigCoeffGroupFlag[uiCGBlkPos] = 0u;
          baseCost                        = costZeroCG;
          costCoeffGroupSig[iCGScanPos]   = cgCost0;
          cgHadGt1                        = false;
          for (Int iScanPosinCG = static_cast<Int>(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
          {
            const Int  iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;
            const UInt uiBlkPos = codingParameters.scan[iScanPos];
            if (piDstCoeff[uiBlkPos] != 0)
            {
              piDstCoeff[uiBlkPos] = 0;
              costCoeff[iScanPos]  = costCoeff0[iScanPos];
              costSig[iScanPos]    = 0;
            }
          }
        }
      }
    }
    else
    {
      uiSigCoeffGroupFlag[uiCGBlkPos] = 1u;
    }

    prevCgHadGt1 = cgHadGt1;
  }

  // Step C: Optimal Last Position & CBF=0 check.
  const UInt ctxCbf         = params.qtCbfCtx + getCBFContextOffset(compID);
  int64_t    bestCost       = blockUncodedCost + rateToCost(rateTable.quantCbpBits[ctxCbf][0], lamPerBit);
  baseCost                 += rateToCost(rateTable.quantCbpBits[ctxCbf][1], lamPerBit);
  Int        iBestLastIdxP1 = 0;

  Bool bFoundLast = false;
  for (Int iCGScanPos = iCGLastScanPos; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    baseCost -= costCoeffGroupSig[iCGScanPos];
    if (uiSigCoeffGroupFlag[uiCGBlkPos] != 0u)
    {
      for (Int iScanPosinCG = static_cast<Int>(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
      {
        const Int iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;
        if (iScanPos > iLastScanPos)
        {
          continue;
        }
        const UInt uiBlkPos = codingParameters.scan[iScanPos];
        if (piDstCoeff[uiBlkPos] != 0)
        {
          const UInt    uiPosY = uiBlkPos >> uiLog2BlkWidth;
          const UInt    uiPosX = uiBlkPos - (uiPosY << uiLog2BlkWidth);
          const int64_t costLast = (codingParameters.scanType == SCAN_VER)
                                     ? getRateLastCost(rateTable, lamPerBit, sizeIdx, uiPosY, uiPosX, channelType)
                                     : getRateLastCost(rateTable, lamPerBit, sizeIdx, uiPosX, uiPosY, channelType);
          const int64_t totalCost = baseCost + costLast - costSig[iScanPos];

          if (totalCost < bestCost)
          {
            iBestLastIdxP1 = iScanPos + 1;
            bestCost       = totalCost;
          }
          if (piDstCoeff[uiBlkPos] > 1)
          {
            bFoundLast = true;
            break;
          }
          baseCost -= costCoeff[iScanPos];
          baseCost += costCoeff0[iScanPos];
        }
        else
        {
          baseCost -= costSig[iScanPos];
        }
      }
      if (bFoundLast)
      {
        break;
      }
    }
  }

  for (Int scanPos = 0; scanPos < iBestLastIdxP1; ++scanPos)
  {
    const UInt   blkPos = codingParameters.scan[scanPos];
    const TCoeff level  = piDstCoeff[blkPos];
    uiAbsSum += level;
    piDstCoeff[blkPos] = (plSrcCoeff[blkPos] < 0) ? -level : level;
  }

  for (Int scanPos = iBestLastIdxP1; scanPos <= iLastScanPos; ++scanPos)
  {
    piDstCoeff[codingParameters.scan[scanPos]] = 0;
  }

  // Step D: Rate-aware 1-pass integer HDQ-SDH (0 extra arrays; only needs deltaU).
  if (params.signDataHiding && uiAbsSum >= 2)
  {
    const int64_t rdFactor = FixedPointQuantConst::kSdhRdFactor[static_cast<size_t>(cQP.rem)];
    signBitHidingHdqInt(piDstCoeff, plSrcCoeff, deltaU, codingParameters, maxLog2TrDynamicRange, rdFactor, uiAbsSum);
  }
}

TCoeff repairSdhParityMonotonic(TCoeff*                          coeff,
                                UInt                             width,
                                UInt                             height,
                                const TUEntropyCodingParameters& codingParameters)
{
  const UInt groupSize = 1u << MLS_CG_SIZE;
  const Int  numGroups = static_cast<Int>(width * height) >> MLS_CG_SIZE;

  for (Int subSet = numGroups - 1; subSet >= 0; --subSet)
  {
    const Int subPos         = subSet << MLS_CG_SIZE;
    Int       firstNZPosInCG = static_cast<Int>(groupSize);
    Int       lastNZPosInCG  = -1;

    for (Int n = static_cast<Int>(groupSize) - 1; n >= 0; --n)
    {
      if (coeff[codingParameters.scan[n + subPos]] != 0)
      {
        lastNZPosInCG = n;
        break;
      }
    }
    if (lastNZPosInCG < 0)
    {
      continue;
    }

    for (Int n = 0; n < static_cast<Int>(groupSize); ++n)
    {
      if (coeff[codingParameters.scan[n + subPos]] != 0)
      {
        firstNZPosInCG = n;
        break;
      }
    }

    if (lastNZPosInCG - firstNZPosInCG < SBH_THRESHOLD)
    {
      continue;
    }

    Int cgAbsSum = 0;
    for (Int n = firstNZPosInCG; n <= lastNZPosInCG; ++n)
    {
      const TCoeff v = coeff[codingParameters.scan[n + subPos]];
      cgAbsSum += (v < 0) ? -static_cast<Int>(v) : static_cast<Int>(v);
    }

    const TCoeff firstVal = coeff[codingParameters.scan[subPos + firstNZPosInCG]];
    const UInt   signBit  = (firstVal > 0) ? 0u : 1u;
    if (signBit == static_cast<UInt>(cgAbsSum & 1))
    {
      continue;
    }

    bool repaired = false;
    for (Int n = lastNZPosInCG; n > firstNZPosInCG; --n)
    {
      const UInt blkPos = codingParameters.scan[n + subPos];
      TCoeff&    c      = coeff[blkPos];
      const Int  absC   = (c < 0) ? -static_cast<Int>(c) : static_cast<Int>(c);
      if (absC >= 2)
      {
        c        = (c > 0) ? (c - 1) : (c + 1);
        repaired = true;
        break;
      }
    }

    if (!repaired)
    {
      coeff[codingParameters.scan[subPos + lastNZPosInCG]] = 0;
    }
  }

  TCoeff absSum = 0;
  const UInt totalCoeffs = width * height;
  for (UInt i = 0; i < totalCoeffs; ++i)
  {
    const TCoeff v = coeff[i];
    absSum += (v < 0) ? -v : v;
  }
  return absSum;
}
