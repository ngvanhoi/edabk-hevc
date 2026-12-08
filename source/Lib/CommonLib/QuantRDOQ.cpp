#include "QuantRDOQ.h"
#include "BenchCounters.h"
#include "ContextModelling.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
struct CoeffGroupRDStats
{
  Int    iNNZbeforePos0;
  Double d64CodedLevelandDist;
  Double d64UncodedDist;
  Double d64SigCost;
  Double d64SigCost_0;
};
} // namespace

QuantRDOQ::QuantRDOQ()
{
  m_pcEstBitsSbac = new estBitsSbacStruct;
  initErrScaleTables();
}

QuantRDOQ::~QuantRDOQ()
{
  delete m_pcEstBitsSbac;
  m_pcEstBitsSbac = nullptr;
  destroyErrScaleTables();
}

void QuantRDOQ::initErrScaleTables()
{
  for (UInt sizeId = 0; sizeId < SCALING_LIST_SIZE_NUM; ++sizeId)
  {
    for (UInt qp = 0; qp < SCALING_LIST_REM_NUM; ++qp)
    {
      for (UInt listId = 0; listId < SCALING_LIST_NUM; ++listId)
      {
        m_errScale[sizeId][listId][qp] = new Double[g_scalingListSize[sizeId]];
      }
    }
  }
}

void QuantRDOQ::destroyErrScaleTables()
{
  for (UInt sizeId = 0; sizeId < SCALING_LIST_SIZE_NUM; ++sizeId)
  {
    for (UInt listId = 0; listId < SCALING_LIST_NUM; ++listId)
    {
      for (UInt qp = 0; qp < SCALING_LIST_REM_NUM; ++qp)
      {
        delete[] m_errScale[sizeId][listId][qp];
        m_errScale[sizeId][listId][qp] = nullptr;
      }
    }
  }
}

void QuantRDOQ::setErrScaleCoeff(UInt list, UInt size, Int qp,
                                 const Int maxLog2TrDynamicRange[MAX_NUM_CHANNEL_TYPE],
                                 const BitDepths& bitDepths)
{
  const UInt uiLog2TrSize = g_aucConvertToBit[g_scalingListSizeX[size]] + 2;
  const ChannelType channelType = ((list == 0) || (list == MAX_NUM_COMPONENT)) ? CHANNEL_TYPE_LUMA : CHANNEL_TYPE_CHROMA;

  const Int channelBitDepth = bitDepths.recon[channelType];
  const Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange[channelType]);

  const UInt uiMaxNumCoeff = g_scalingListSize[size];
  const Int* piQuantcoeff  = getQuantCoeff(list, qp, size);
  Double* pdErrScale       = getErrScaleCoeff(list, size, qp);

  Double dErrScale = Double(1 << SCALE_BITS);
  dErrScale = dErrScale * std::pow(2.0, (-2.0 * iTransformShift));

  for (UInt i = 0; i < uiMaxNumCoeff; ++i)
  {
    pdErrScale[i] = dErrScale / piQuantcoeff[i] / piQuantcoeff[i];
  }

  getErrScaleCoeffNoScalingList(list, size, qp) =
    dErrScale / g_quantScales[qp] / g_quantScales[qp];
}

void QuantRDOQ::quant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
                      TCoeff& uiAbsSum, const QpParam& cQP)
{
  const UInt uiWidth  = source.width;
  const UInt uiHeight = source.height;
  const Bool useRDOQ  = params.useTransformSkip ? m_useRDOQTS : m_useRDOQ;

  if (useRDOQ)
  {
    if (!m_useSelectiveRDOQ || needRDOQ(params, source, cQP))
    {
      rateDistOptQuant(params, source, destination, uiAbsSum, cQP);
    }
    else
    {
      std::memset(destination.buf, 0, sizeof(TCoeff) * uiWidth * uiHeight);
      uiAbsSum = 0;
    }
  }
  else
  {
    quantScalar(params, source, destination, uiAbsSum, cQP);
  }
}

void QuantRDOQ::rateDistOptQuant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
                                 TCoeff& uiAbsSum, const QpParam& cQP)
{
  EDABK_BENCH_INC_RDOQ();
  const ComponentID compID      = params.compID;
  const TCoeff* plSrcCoeff      = source.buf;
  TCoeff* piDstCoeff            = destination.buf;
  const UInt uiWidth            = source.width;
  const UInt uiHeight           = source.height;
  const ChannelType channelType = toChannelType(compID);
  const UInt uiLog2TrSize       = params.log2TrSize;

  const Bool extendedPrecision     = params.extendedPrecision;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;
  const Int  channelBitDepth       = params.channelBitDepth;

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (params.useTransformSkip && extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Bool bUseGolombRiceParameterAdaptation = params.persistentRiceAdaptation;
  const UInt initialGolombRiceParameter        = m_pcEstBitsSbac->golombRiceAdaptationStatistics[params.golombRiceStatsIdx] / RExt__GOLOMB_RICE_INCREMENT_DIVISOR;
  UInt uiGoRiceParam                           = initialGolombRiceParameter;
  Double d64BlockUncodedCost                   = 0;
  const UInt uiLog2BlockWidth                  = g_aucConvertToBit[uiWidth] + 2;
  const UInt uiLog2BlockHeight                 = g_aucConvertToBit[uiHeight] + 2;
  const UInt uiMaxNumCoeff                     = uiWidth * uiHeight;
  assert(compID < MAX_NUM_COMPONENT);

  const Int scalingListType = params.scalingListType;
  assert(scalingListType < SCALING_LIST_NUM);

  Double pdCostCoeff[MAX_TU_SIZE * MAX_TU_SIZE];
  Double pdCostSig[MAX_TU_SIZE * MAX_TU_SIZE];
  Double pdCostCoeff0[MAX_TU_SIZE * MAX_TU_SIZE];
  std::memset(pdCostCoeff, 0, sizeof(Double) * uiMaxNumCoeff);
  std::memset(pdCostSig, 0, sizeof(Double) * uiMaxNumCoeff);
  Int rateIncUp[MAX_TU_SIZE * MAX_TU_SIZE];
  Int rateIncDown[MAX_TU_SIZE * MAX_TU_SIZE];
  Int sigRateDelta[MAX_TU_SIZE * MAX_TU_SIZE];
  TCoeff deltaU[MAX_TU_SIZE * MAX_TU_SIZE];
  std::memset(rateIncUp, 0, sizeof(Int) * uiMaxNumCoeff);
  std::memset(rateIncDown, 0, sizeof(Int) * uiMaxNumCoeff);
  std::memset(sigRateDelta, 0, sizeof(Int) * uiMaxNumCoeff);
  std::memset(deltaU, 0, sizeof(TCoeff) * uiMaxNumCoeff);

  const Int iQBits = QUANT_SHIFT + cQP.per + iTransformShift;
  const Double* const pdErrScale = getErrScaleCoeff(scalingListType, (uiLog2TrSize - 2), cQP.rem);
  const Int* const piQCoef       = getQuantCoeff(scalingListType, cQP.rem, (uiLog2TrSize - 2));

  const Bool enableScalingLists             = getUseScalingList(uiWidth, uiHeight, (params.useTransformSkip != 0));
  const Int  defaultQuantisationCoefficient = g_quantScales[cQP.rem];
  const Double defaultErrorScale            = getErrScaleCoeffNoScalingList(scalingListType, (uiLog2TrSize - 2), cQP.rem);

  const TCoeff entropyCodingMinimum = -(1 << maxLog2TrDynamicRange);
  const TCoeff entropyCodingMaximum =  (1 << maxLog2TrDynamicRange) - 1;

  const TUEntropyCodingParameters& codingParameters = params.codingParameters;
  const UInt uiCGSize = (1 << MLS_CG_SIZE);

  Double pdCostCoeffGroupSig[MLS_GRP_NUM];
  UInt uiSigCoeffGroupFlag[MLS_GRP_NUM];
  Int iCGLastScanPos = -1;

  UInt   uiCtxSet     = 0;
  Int    c1           = 1;
  Int    c2           = 0;
  Double d64BaseCost  = 0;
  Int    iLastScanPos = -1;

  UInt c1Idx = 0;
  UInt c2Idx = 0;
  Int baseLevel;

  std::memset(pdCostCoeffGroupSig, 0, sizeof(Double) * MLS_GRP_NUM);
  std::memset(uiSigCoeffGroupFlag, 0, sizeof(UInt) * MLS_GRP_NUM);

  const UInt uiCGNum = (uiWidth * uiHeight) >> MLS_CG_SIZE;
  Int iScanPos;
  CoeffGroupRDStats rdStats;

  const UInt significanceMapContextOffset = getSignificanceMapContextOffset(compID);

  for (Int iCGScanPos = Int(uiCGNum) - 1; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    const UInt uiCGPosY   = uiCGBlkPos / codingParameters.widthInGroups;
    const UInt uiCGPosX   = uiCGBlkPos - (uiCGPosY * codingParameters.widthInGroups);

    std::memset(&rdStats, 0, sizeof(CoeffGroupRDStats));

    const Int patternSigCtx = calcPatternSigCtx(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                codingParameters.widthInGroups, codingParameters.heightInGroups);

    for (Int iScanPosinCG = Int(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
    {
      iScanPos = iCGScanPos * Int(uiCGSize) + iScanPosinCG;
      const UInt uiBlkPos = codingParameters.scan[iScanPos];

      const Int    quantisationCoefficient = enableScalingLists ? piQCoef[uiBlkPos]    : defaultQuantisationCoefficient;
      const Double errorScale              = enableScalingLists ? pdErrScale[uiBlkPos] : defaultErrorScale;

      const Int64 tmpLevel = Int64(std::abs(plSrcCoeff[uiBlkPos])) * quantisationCoefficient;
      const Intermediate_Int lLevelDouble =
        Intermediate_Int(std::min<Int64>(tmpLevel, std::numeric_limits<Intermediate_Int>::max() - (Intermediate_Int(1) << (iQBits - 1))));

      const UInt uiMaxAbsLevel = std::min<UInt>(UInt(entropyCodingMaximum),
                                                UInt((lLevelDouble + (Intermediate_Int(1) << (iQBits - 1))) >> iQBits));

      const Double dErr       = Double(lLevelDouble);
      pdCostCoeff0[iScanPos]  = dErr * dErr * errorScale;
      d64BlockUncodedCost    += pdCostCoeff0[iScanPos];
      piDstCoeff[uiBlkPos]    = uiMaxAbsLevel;

      if (uiMaxAbsLevel > 0 && iLastScanPos < 0)
      {
        iLastScanPos   = iScanPos;
        uiCtxSet       = getContextSetIndex(compID, (iScanPos >> MLS_CG_SIZE), 0);
        iCGLastScanPos = iCGScanPos;
      }

      if (iLastScanPos >= 0)
      {
        UInt uiLevel;
        const UInt uiOneCtx = (NUM_ONE_FLAG_CTX_PER_SET * uiCtxSet) + c1;
        const UInt uiAbsCtx = (NUM_ABS_FLAG_CTX_PER_SET * uiCtxSet) + c2;

        if (iScanPos == iLastScanPos)
        {
          uiLevel = xGetCodedLevel(pdCostCoeff[iScanPos], pdCostCoeff0[iScanPos], pdCostSig[iScanPos],
                                   lLevelDouble, uiMaxAbsLevel, significanceMapContextOffset, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                   c1Idx, c2Idx, iQBits, errorScale, 1, extendedPrecision, maxLog2TrDynamicRange);
        }
        else
        {
          const UShort uiCtxSig = significanceMapContextOffset + getSigCtxInc(patternSigCtx, codingParameters, iScanPos,
                                                                              uiLog2BlockWidth, uiLog2BlockHeight, channelType);

          uiLevel = xGetCodedLevel(pdCostCoeff[iScanPos], pdCostCoeff0[iScanPos], pdCostSig[iScanPos],
                                   lLevelDouble, uiMaxAbsLevel, uiCtxSig, uiOneCtx, uiAbsCtx, uiGoRiceParam,
                                   c1Idx, c2Idx, iQBits, errorScale, 0, extendedPrecision, maxLog2TrDynamicRange);

          sigRateDelta[uiBlkPos] = m_pcEstBitsSbac->significantBits[uiCtxSig][1] - m_pcEstBitsSbac->significantBits[uiCtxSig][0];
        }

        deltaU[uiBlkPos] = TCoeff((lLevelDouble - (Intermediate_Int(uiLevel) << iQBits)) >> (iQBits - 8));

        if (uiLevel > 0)
        {
          const Int rateNow      = xGetICRate(uiLevel, uiOneCtx, uiAbsCtx, uiGoRiceParam, c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange);
          rateIncUp[uiBlkPos]    = xGetICRate(uiLevel + 1, uiOneCtx, uiAbsCtx, uiGoRiceParam, c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange) - rateNow;
          rateIncDown[uiBlkPos]  = xGetICRate(uiLevel - 1, uiOneCtx, uiAbsCtx, uiGoRiceParam, c1Idx, c2Idx, extendedPrecision, maxLog2TrDynamicRange) - rateNow;
        }
        else
        {
          rateIncUp[uiBlkPos] = m_pcEstBitsSbac->m_greaterOneBits[uiOneCtx][0];
        }
        piDstCoeff[uiBlkPos] = uiLevel;
        d64BaseCost         += pdCostCoeff[iScanPos];

        baseLevel = (c1Idx < C1FLAG_NUMBER) ? (2 + (c2Idx < C2FLAG_NUMBER)) : 1;
        if (Int(uiLevel) >= baseLevel)
        {
          if (uiLevel > 3 * (1u << uiGoRiceParam))
          {
            uiGoRiceParam = bUseGolombRiceParameterAdaptation ? (uiGoRiceParam + 1) : (std::min<UInt>((uiGoRiceParam + 1), 4));
          }
        }
        if (uiLevel >= 1)
        {
          c1Idx++;
        }

        if (uiLevel > 1)
        {
          c1 = 0;
          c2 += (c2 < 2);
          c2Idx++;
        }
        else if ((c1 < 3) && (c1 > 0) && uiLevel)
        {
          c1++;
        }

        if ((iScanPos % Int(uiCGSize) == 0) && (iScanPos > 0))
        {
          uiCtxSet      = getContextSetIndex(compID, ((iScanPos - 1) >> MLS_CG_SIZE), (c1 == 0));
          c1            = 1;
          c2            = 0;
          c1Idx         = 0;
          c2Idx         = 0;
          uiGoRiceParam = initialGolombRiceParameter;
        }
      }
      else
      {
        d64BaseCost += pdCostCoeff0[iScanPos];
      }
      rdStats.d64SigCost += pdCostSig[iScanPos];
      if (iScanPosinCG == 0)
      {
        rdStats.d64SigCost_0 = pdCostSig[iScanPos];
      }
      if (piDstCoeff[uiBlkPos])
      {
        uiSigCoeffGroupFlag[uiCGBlkPos] = 1;
        rdStats.d64CodedLevelandDist += pdCostCoeff[iScanPos] - pdCostSig[iScanPos];
        rdStats.d64UncodedDist       += pdCostCoeff0[iScanPos];
        if (iScanPosinCG != 0)
        {
          rdStats.iNNZbeforePos0++;
        }
      }
    }

    if (iCGLastScanPos >= 0)
    {
      if (iCGScanPos)
      {
        if (uiSigCoeffGroupFlag[uiCGBlkPos] == 0)
        {
          const UInt uiCtxSig = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                        codingParameters.widthInGroups, codingParameters.heightInGroups);
          d64BaseCost += xGetRateSigCoeffGroup(0, uiCtxSig) - rdStats.d64SigCost;
          pdCostCoeffGroupSig[iCGScanPos] = xGetRateSigCoeffGroup(0, uiCtxSig);
        }
        else
        {
          if (iCGScanPos < iCGLastScanPos)
          {
            if (rdStats.iNNZbeforePos0 == 0)
            {
              d64BaseCost        -= rdStats.d64SigCost_0;
              rdStats.d64SigCost -= rdStats.d64SigCost_0;
            }
            Double d64CostZeroCG = d64BaseCost;
            const UInt uiCtxSig = getSigCoeffGroupCtxInc(uiSigCoeffGroupFlag, uiCGPosX, uiCGPosY,
                                                          codingParameters.widthInGroups, codingParameters.heightInGroups);

            if (iCGScanPos < iCGLastScanPos)
            {
              d64BaseCost   += xGetRateSigCoeffGroup(1, uiCtxSig);
              d64CostZeroCG += xGetRateSigCoeffGroup(0, uiCtxSig);
              pdCostCoeffGroupSig[iCGScanPos] = xGetRateSigCoeffGroup(1, uiCtxSig);
            }

            d64CostZeroCG += rdStats.d64UncodedDist;
            d64CostZeroCG -= rdStats.d64CodedLevelandDist;
            d64CostZeroCG -= rdStats.d64SigCost;

            if (d64CostZeroCG < d64BaseCost)
            {
              uiSigCoeffGroupFlag[uiCGBlkPos] = 0;
              d64BaseCost = d64CostZeroCG;
              if (iCGScanPos < iCGLastScanPos)
              {
                pdCostCoeffGroupSig[iCGScanPos] = xGetRateSigCoeffGroup(0, uiCtxSig);
              }
              for (Int iScanPosinCG = Int(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
              {
                iScanPos = iCGScanPos * Int(uiCGSize) + iScanPosinCG;
                const UInt uiBlkPos = codingParameters.scan[iScanPos];

                if (piDstCoeff[uiBlkPos])
                {
                  piDstCoeff[uiBlkPos]   = 0;
                  pdCostCoeff[iScanPos]  = pdCostCoeff0[iScanPos];
                  pdCostSig[iScanPos]    = 0;
                }
              }
            }
          }
        }
      }
      else
      {
        uiSigCoeffGroupFlag[uiCGBlkPos] = 1;
      }
    }
  }

  if (iLastScanPos < 0)
  {
    return;
  }

  Double d64BestCost = 0;
  Int ui16CtxCbf     = 0;
  Int iBestLastIdxP1 = 0;
  if (params.useRootCbfCtx)
  {
    ui16CtxCbf   = 0;
    d64BestCost  = d64BlockUncodedCost + xGetICost(m_pcEstBitsSbac->blockRootCbpBits[ui16CtxCbf][0]);
    d64BaseCost += xGetICost(m_pcEstBitsSbac->blockRootCbpBits[ui16CtxCbf][1]);
  }
  else
  {
    ui16CtxCbf   = params.qtCbfCtx;
    ui16CtxCbf  += getCBFContextOffset(compID);
    d64BestCost  = d64BlockUncodedCost + xGetICost(m_pcEstBitsSbac->blockCbpBits[ui16CtxCbf][0]);
    d64BaseCost += xGetICost(m_pcEstBitsSbac->blockCbpBits[ui16CtxCbf][1]);
  }

  Bool bFoundLast = false;
  for (Int iCGScanPos = iCGLastScanPos; iCGScanPos >= 0; --iCGScanPos)
  {
    const UInt uiCGBlkPos = codingParameters.scanCG[iCGScanPos];
    d64BaseCost -= pdCostCoeffGroupSig[iCGScanPos];
    if (uiSigCoeffGroupFlag[uiCGBlkPos])
    {
      for (Int iScanPosinCG = Int(uiCGSize) - 1; iScanPosinCG >= 0; --iScanPosinCG)
      {
        iScanPos = iCGScanPos * Int(uiCGSize) + iScanPosinCG;
        if (iScanPos > iLastScanPos)
        {
          continue;
        }
        const UInt uiBlkPos = codingParameters.scan[iScanPos];
        if (piDstCoeff[uiBlkPos])
        {
          const UInt uiPosY = uiBlkPos >> uiLog2BlockWidth;
          const UInt uiPosX = uiBlkPos - (uiPosY << uiLog2BlockWidth);

          const Double d64CostLast = codingParameters.scanType == SCAN_VER ? xGetRateLast(uiPosY, uiPosX, compID)
                                                                           : xGetRateLast(uiPosX, uiPosY, compID);
          const Double totalCost   = d64BaseCost + d64CostLast - pdCostSig[iScanPos];

          if (totalCost < d64BestCost)
          {
            iBestLastIdxP1 = iScanPos + 1;
            d64BestCost    = totalCost;
          }
          if (piDstCoeff[uiBlkPos] > 1)
          {
            bFoundLast = true;
            break;
          }
          d64BaseCost -= pdCostCoeff[iScanPos];
          d64BaseCost += pdCostCoeff0[iScanPos];
        }
        else
        {
          d64BaseCost -= pdCostSig[iScanPos];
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
    const Int blkPos   = codingParameters.scan[scanPos];
    const TCoeff level = piDstCoeff[blkPos];
    uiAbsSum += level;
    piDstCoeff[blkPos] = (plSrcCoeff[blkPos] < 0) ? -level : level;
  }

  for (Int scanPos = iBestLastIdxP1; scanPos <= iLastScanPos; ++scanPos)
  {
    piDstCoeff[codingParameters.scan[scanPos]] = 0;
  }

  if (params.signDataHiding && uiAbsSum >= 2)
  {
    const Double inverseQuantScale = Double(g_invQuantScales[cQP.rem]);
    const Int64 rdFactor = Int64(inverseQuantScale * inverseQuantScale * (1 << (2 * cQP.per)) / m_dLambda / 16 + 0.5);

    Int lastCG = -1;
    Int absSum = 0;

    for (Int subSet = Int(uiWidth * uiHeight - 1) >> MLS_CG_SIZE; subSet >= 0; --subSet)
    {
      const Int subPos = subSet << MLS_CG_SIZE;
      Int firstNZPosInCG = uiCGSize;
      Int lastNZPosInCG  = -1;
      absSum = 0;

      for (Int n = Int(uiCGSize) - 1; n >= 0; --n)
      {
        if (piDstCoeff[codingParameters.scan[n + subPos]])
        {
          lastNZPosInCG = n;
          break;
        }
      }

      for (Int n = 0; n < Int(uiCGSize); ++n)
      {
        if (piDstCoeff[codingParameters.scan[n + subPos]])
        {
          firstNZPosInCG = n;
          break;
        }
      }

      for (Int n = firstNZPosInCG; n <= lastNZPosInCG; ++n)
      {
        absSum += Int(piDstCoeff[codingParameters.scan[n + subPos]]);
      }

      if (lastNZPosInCG >= 0 && lastCG == -1)
      {
        lastCG = 1;
      }

      if (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD)
      {
        const UInt signbit = (piDstCoeff[codingParameters.scan[subPos + firstNZPosInCG]] > 0) ? 0 : 1;
        if (signbit != UInt(absSum & 0x1))
        {
          Int64 minCostInc = std::numeric_limits<Int64>::max();
          Int64 curCost    = std::numeric_limits<Int64>::max();
          Int minPos = -1;
          Int finalChange = 0;
          Int curChange = 0;

          for (Int n = (lastCG == 1 ? lastNZPosInCG : Int(uiCGSize) - 1); n >= 0; --n)
          {
            const UInt uiBlkPos = codingParameters.scan[n + subPos];
            if (piDstCoeff[uiBlkPos] != 0)
            {
              const Int64 costUp   = rdFactor * (-deltaU[uiBlkPos]) + rateIncUp[uiBlkPos];
              Int64 costDown       = rdFactor * (deltaU[uiBlkPos])  + rateIncDown[uiBlkPos]
                                     - ((std::abs(piDstCoeff[uiBlkPos]) == 1) ? sigRateDelta[uiBlkPos] : 0);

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
                  curCost = std::numeric_limits<Int64>::max();
                }
                else
                {
                  curCost = costDown;
                }
              }
            }
            else
            {
              curCost   = rdFactor * (-std::abs(deltaU[uiBlkPos])) + (1 << 15) + rateIncUp[uiBlkPos] + sigRateDelta[uiBlkPos];
              curChange = 1;

              if (n < firstNZPosInCG)
              {
                const UInt thissignbit = (plSrcCoeff[uiBlkPos] >= 0) ? 0 : 1;
                if (thissignbit != signbit)
                {
                  curCost = std::numeric_limits<Int64>::max();
                }
              }
            }

            if (curCost < minCostInc)
            {
              minCostInc  = curCost;
              finalChange = curChange;
              minPos      = Int(uiBlkPos);
            }
          }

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

inline UInt QuantRDOQ::xGetCodedLevel(Double& rd64CodedCost, Double& rd64CodedCost0, Double& rd64CodedCostSig,
                                      Intermediate_Int lLevelDouble, UInt uiMaxAbsLevel,
                                      UShort ui16CtxNumSig, UShort ui16CtxNumOne, UShort ui16CtxNumAbs,
                                      UShort ui16AbsGoRice, UInt c1Idx, UInt c2Idx, Int iQBits,
                                      Double errorScale, Bool bLast, Bool useLimitedPrefixLength,
                                      Int maxLog2TrDynamicRange) const
{
  Double dCurrCostSig   = 0;
  UInt   uiBestAbsLevel = 0;

  if (!bLast && uiMaxAbsLevel < 3)
  {
    rd64CodedCostSig = xGetRateSigCoef(0, ui16CtxNumSig);
    rd64CodedCost    = rd64CodedCost0 + rd64CodedCostSig;
    if (uiMaxAbsLevel == 0)
    {
      return uiBestAbsLevel;
    }
  }
  else
  {
    rd64CodedCost = MAX_DOUBLE;
  }

  if (!bLast)
  {
    dCurrCostSig = xGetRateSigCoef(1, ui16CtxNumSig);
  }

  const UInt uiMinAbsLevel = (uiMaxAbsLevel > 1 ? uiMaxAbsLevel - 1 : 1);
  for (Int uiAbsLevel = Int(uiMaxAbsLevel); uiAbsLevel >= Int(uiMinAbsLevel); --uiAbsLevel)
  {
    const Double dErr      = Double(lLevelDouble - (Intermediate_Int(uiAbsLevel) << iQBits));
    Double       dCurrCost = dErr * dErr * errorScale + xGetICost(xGetICRate(uiAbsLevel, ui16CtxNumOne, ui16CtxNumAbs, ui16AbsGoRice,
                                                                             c1Idx, c2Idx, useLimitedPrefixLength, maxLog2TrDynamicRange));
    dCurrCost += dCurrCostSig;

    if (dCurrCost < rd64CodedCost)
    {
      uiBestAbsLevel   = UInt(uiAbsLevel);
      rd64CodedCost    = dCurrCost;
      rd64CodedCostSig = dCurrCostSig;
    }
  }

  return uiBestAbsLevel;
}

inline Int QuantRDOQ::xGetICRate(UInt uiAbsLevel, UShort ui16CtxNumOne, UShort ui16CtxNumAbs,
                                 UShort ui16AbsGoRice, UInt c1Idx, UInt c2Idx,
                                 Bool useLimitedPrefixLength, Int maxLog2TrDynamicRange) const
{
  Int iRate = Int(xGetIEPRate());
  const UInt baseLevel = (c1Idx < C1FLAG_NUMBER) ? (2 + (c2Idx < C2FLAG_NUMBER)) : 1;

  if (uiAbsLevel >= baseLevel)
  {
    UInt symbol = uiAbsLevel - baseLevel;
    UInt length;
    if (symbol < (COEF_REMAIN_BIN_REDUCTION << ui16AbsGoRice))
    {
      length = symbol >> ui16AbsGoRice;
      iRate += (length + 1 + ui16AbsGoRice) << 15;
    }
    else if (useLimitedPrefixLength)
    {
      const UInt maximumPrefixLength = (32 - (COEF_REMAIN_BIN_REDUCTION + maxLog2TrDynamicRange));
      UInt prefixLength = 0;
      const UInt suffix = (symbol >> ui16AbsGoRice) - COEF_REMAIN_BIN_REDUCTION;

      while ((prefixLength < maximumPrefixLength) && (suffix > ((2u << prefixLength) - 2)))
      {
        prefixLength++;
      }

      const UInt suffixLength = (prefixLength == maximumPrefixLength) ? (maxLog2TrDynamicRange - ui16AbsGoRice)
                                                                      : (prefixLength + 1);
      iRate += (COEF_REMAIN_BIN_REDUCTION + prefixLength + suffixLength + ui16AbsGoRice) << 15;
    }
    else
    {
      length = ui16AbsGoRice;
      symbol = symbol - (COEF_REMAIN_BIN_REDUCTION << ui16AbsGoRice);
      while (symbol >= (1u << length))
      {
        symbol -= (1u << (length++));
      }
      iRate += (COEF_REMAIN_BIN_REDUCTION + length + 1 - ui16AbsGoRice + length) << 15;
    }

    if (c1Idx < C1FLAG_NUMBER)
    {
      iRate += m_pcEstBitsSbac->m_greaterOneBits[ui16CtxNumOne][1];
      if (c2Idx < C2FLAG_NUMBER)
      {
        iRate += m_pcEstBitsSbac->m_levelAbsBits[ui16CtxNumAbs][1];
      }
    }
  }
  else if (uiAbsLevel == 1)
  {
    iRate += m_pcEstBitsSbac->m_greaterOneBits[ui16CtxNumOne][0];
  }
  else if (uiAbsLevel == 2)
  {
    iRate += m_pcEstBitsSbac->m_greaterOneBits[ui16CtxNumOne][1];
    iRate += m_pcEstBitsSbac->m_levelAbsBits[ui16CtxNumAbs][0];
  }
  else
  {
    iRate = 0;
  }

  return iRate;
}

inline Double QuantRDOQ::xGetRateSigCoeffGroup(UShort uiSignificanceCoeffGroup, UShort ui16CtxNumSig) const
{
  return xGetICost(m_pcEstBitsSbac->significantCoeffGroupBits[ui16CtxNumSig][uiSignificanceCoeffGroup]);
}

inline Double QuantRDOQ::xGetRateLast(UInt uiPosX, UInt uiPosY, ComponentID component) const
{
  const UInt uiCtxX = g_uiGroupIdx[uiPosX];
  const UInt uiCtxY = g_uiGroupIdx[uiPosY];

  Double uiCost = m_pcEstBitsSbac->lastXBits[toChannelType(component)][uiCtxX]
                + m_pcEstBitsSbac->lastYBits[toChannelType(component)][uiCtxY];

  if (uiCtxX > 3)
  {
    uiCost += xGetIEPRate() * ((uiCtxX - 2) >> 1);
  }
  if (uiCtxY > 3)
  {
    uiCost += xGetIEPRate() * ((uiCtxY - 2) >> 1);
  }
  return xGetICost(uiCost);
}

inline Double QuantRDOQ::xGetRateSigCoef(UShort uiSignificance, UShort ui16CtxNumSig) const
{
  return xGetICost(m_pcEstBitsSbac->significantBits[ui16CtxNumSig][uiSignificance]);
}

inline Double QuantRDOQ::xGetICost(Double dRate) const
{
  return m_dLambda * dRate;
}

inline Double QuantRDOQ::xGetIEPRate() const
{
  return 32768;
}
