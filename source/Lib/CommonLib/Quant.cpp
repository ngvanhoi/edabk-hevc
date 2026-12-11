#include "Quant.h"
#include "ChromaFormat.h"
#include "Rom.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <limits>

QpParam::QpParam(const Int          qpy,
                 const ChannelType  chType,
                 const Int          qpBdOffset,
                 const Int          chromaQPOffset,
                 const ChromaFormat chFmt)
{
  Int baseQp;
  if (isLuma(chType))
  {
    baseQp = qpy + qpBdOffset;
  }
  else
  {
    baseQp = Clip3(-qpBdOffset, (chromaQPMappingTableSize - 1), qpy + chromaQPOffset);
    if (baseQp < 0)
    {
      baseQp = baseQp + qpBdOffset;
    }
    else
    {
      baseQp = getScaledChromaQP(baseQp, chFmt) + qpBdOffset;
    }
  }

  Qp  = baseQp;
  per = baseQp / 6;
  rem = baseQp % 6;
}

Quant::Quant()
{
  initScalingListTables();
}

Quant::~Quant()
{
  destroyScalingListTables();
}

void Quant::initScalingListTables()
{
  for (UInt sizeId = 0; sizeId < SCALING_LIST_SIZE_NUM; ++sizeId)
  {
    for (UInt qp = 0; qp < SCALING_LIST_REM_NUM; ++qp)
    {
      for (UInt listId = 0; listId < SCALING_LIST_NUM; ++listId)
      {
        m_quantCoef[sizeId][listId][qp]   = new Int[g_scalingListSize[sizeId]];
        m_dequantCoef[sizeId][listId][qp] = new Int[g_scalingListSize[sizeId]];
      }
    }
  }
}

void Quant::destroyScalingListTables()
{
  for (UInt sizeId = 0; sizeId < SCALING_LIST_SIZE_NUM; ++sizeId)
  {
    for (UInt listId = 0; listId < SCALING_LIST_NUM; ++listId)
    {
      for (UInt qp = 0; qp < SCALING_LIST_REM_NUM; ++qp)
      {
        delete[] m_quantCoef[sizeId][listId][qp];
        m_quantCoef[sizeId][listId][qp] = nullptr;
        delete[] m_dequantCoef[sizeId][listId][qp];
        m_dequantCoef[sizeId][listId][qp] = nullptr;
      }
    }
  }
}

void Quant::signBitHidingHDQ(TCoeff* pQCoef, const TCoeff* pCoef, TCoeff* deltaU,
                             const TUEntropyCodingParameters& codingParameters,
                             const Int maxLog2TrDynamicRange)
{
  const UInt width     = codingParameters.widthInGroups  << MLS_CG_LOG2_WIDTH;
  const UInt height    = codingParameters.heightInGroups << MLS_CG_LOG2_HEIGHT;
  const UInt groupSize = 1 << MLS_CG_SIZE;

  const TCoeff entropyCodingMinimum = -(1 << maxLog2TrDynamicRange);
  const TCoeff entropyCodingMaximum =  (1 << maxLog2TrDynamicRange) - 1;

  Int lastCG = -1;
  Int absSum = 0;

  for (Int subSet = Int(width * height - 1) >> MLS_CG_SIZE; subSet >= 0; --subSet)
  {
    const Int subPos = subSet << MLS_CG_SIZE;
    Int firstNZPosInCG = groupSize;
    Int lastNZPosInCG  = -1;
    absSum = 0;

    for (Int n = Int(groupSize) - 1; n >= 0; --n)
    {
      if (pQCoef[codingParameters.scan[n + subPos]])
      {
        lastNZPosInCG = n;
        break;
      }
    }

    for (Int n = 0; n < Int(groupSize); ++n)
    {
      if (pQCoef[codingParameters.scan[n + subPos]])
      {
        firstNZPosInCG = n;
        break;
      }
    }

    for (Int n = firstNZPosInCG; n <= lastNZPosInCG; ++n)
    {
      absSum += Int(pQCoef[codingParameters.scan[n + subPos]]);
    }

    if (lastNZPosInCG >= 0 && lastCG == -1)
    {
      lastCG = 1;
    }

    if (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD)
    {
      const UInt signbit = (pQCoef[codingParameters.scan[subPos + firstNZPosInCG]] > 0) ? 0 : 1;
      if (signbit != UInt(absSum & 0x1))
      {
        TCoeff curCost    = std::numeric_limits<TCoeff>::max();
        TCoeff minCostInc = std::numeric_limits<TCoeff>::max();
        Int minPos = -1;
        Int finalChange = 0;
        Int curChange = 0;

        for (Int n = (lastCG == 1 ? lastNZPosInCG : Int(groupSize) - 1); n >= 0; --n)
        {
          const UInt blkPos = codingParameters.scan[n + subPos];
          if (pQCoef[blkPos] != 0)
          {
            if (deltaU[blkPos] > 0)
            {
              curCost   = -deltaU[blkPos];
              curChange = 1;
            }
            else
            {
              if (n == firstNZPosInCG && std::abs(pQCoef[blkPos]) == 1)
              {
                curCost = std::numeric_limits<TCoeff>::max();
              }
              else
              {
                curCost   = deltaU[blkPos];
                curChange = -1;
              }
            }
          }
          else
          {
            if (n < firstNZPosInCG)
            {
              const UInt thisSignBit = (pCoef[blkPos] >= 0) ? 0 : 1;
              if (thisSignBit != signbit)
              {
                curCost = std::numeric_limits<TCoeff>::max();
              }
              else
              {
                curCost   = -deltaU[blkPos];
                curChange = 1;
              }
            }
            else
            {
              curCost   = -deltaU[blkPos];
              curChange = 1;
            }
          }

          if (curCost < minCostInc)
          {
            minCostInc  = curCost;
            finalChange = curChange;
            minPos      = Int(blkPos);
          }
        }

        if (pQCoef[minPos] == entropyCodingMaximum || pQCoef[minPos] == entropyCodingMinimum)
        {
          finalChange = -1;
        }

        if (pCoef[minPos] >= 0)
        {
          pQCoef[minPos] += finalChange;
        }
        else
        {
          pQCoef[minPos] -= finalChange;
        }
      }
    }

    if (lastCG == 1)
    {
      lastCG = 0;
    }
  }
}

void Quant::quantScalar(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
                        TCoeff& uiAbsSum, const QpParam& cQP)
{
  const UInt uiWidth        = source.width;
  const UInt uiHeight       = source.height;
  const Int channelBitDepth = params.channelBitDepth;

  const TCoeff* piCoef = source.buf;
  TCoeff* piQCoef      = destination.buf;

  const Bool useTransformSkip      = params.useTransformSkip;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;

  const TUEntropyCodingParameters& codingParameters = params.codingParameters;

  const TCoeff entropyCodingMinimum = -(1 << maxLog2TrDynamicRange);
  const TCoeff entropyCodingMaximum =  (1 << maxLog2TrDynamicRange) - 1;

  TCoeff deltaU[MAX_TU_SIZE * MAX_TU_SIZE];

  const UInt uiLog2TrSize   = params.log2TrSize;
  const Int scalingListType = params.scalingListType;
  assert(scalingListType < SCALING_LIST_NUM);
  Int* piQuantCoeff = getQuantCoeff(scalingListType, cQP.rem, uiLog2TrSize - 2);

  const Bool enableScalingLists             = getUseScalingList(uiWidth, uiHeight, (useTransformSkip != 0));
  const Int  defaultQuantisationCoefficient = g_quantScales[cQP.rem];

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (useTransformSkip && params.extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Int iQBits = QUANT_SHIFT + cQP.per + iTransformShift;
  const Int iAdd   = (params.isIntraSlice ? 171 : 85) << (iQBits - 9);
  const Int qBits8 = iQBits - 8;

  for (UInt uiBlockPos = 0; uiBlockPos < uiWidth * uiHeight; ++uiBlockPos)
  {
    const TCoeff iLevel = piCoef[uiBlockPos];
    const TCoeff iSign  = (iLevel < 0 ? -1 : 1);

    const Int64 tmpLevel = Int64(std::abs(iLevel)) * (enableScalingLists ? piQuantCoeff[uiBlockPos] : defaultQuantisationCoefficient);

    const TCoeff quantisedMagnitude = TCoeff((tmpLevel + iAdd) >> iQBits);
    deltaU[uiBlockPos] = TCoeff((tmpLevel - (Int64(quantisedMagnitude) << iQBits)) >> qBits8);

    uiAbsSum += quantisedMagnitude;
    const TCoeff quantisedCoefficient = quantisedMagnitude * iSign;
    piQCoef[uiBlockPos] = Clip3<TCoeff>(entropyCodingMinimum, entropyCodingMaximum, quantisedCoefficient);
  }

  if (params.signDataHiding)
  {
    if (uiAbsSum >= 2)
    {
      signBitHidingHDQ(piQCoef, piCoef, deltaU, codingParameters, maxLog2TrDynamicRange);
    }
  }
}

Bool Quant::needRDOQ(const TuQuantParams& params, CCoeffBuf source, const QpParam& cQP)
{
  const UInt uiWidth        = source.width;
  const UInt uiHeight       = source.height;
  const Int channelBitDepth = params.channelBitDepth;
  const TCoeff* piCoef      = source.buf;

  const Bool useTransformSkip      = params.useTransformSkip;
  const Int  maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;
  const UInt uiLog2TrSize          = params.log2TrSize;

  const Int scalingListType = params.scalingListType;
  assert(scalingListType < SCALING_LIST_NUM);
  Int* piQuantCoeff = getQuantCoeff(scalingListType, cQP.rem, uiLog2TrSize - 2);

  const Bool enableScalingLists             = getUseScalingList(uiWidth, uiHeight, (useTransformSkip != 0));
  const Int  defaultQuantisationCoefficient = g_quantScales[cQP.rem];

  Int iTransformShift = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  if (useTransformSkip && params.extendedPrecision)
  {
    iTransformShift = std::max<Int>(0, iTransformShift);
  }

  const Int iQBits = QUANT_SHIFT + cQP.per + iTransformShift;
  const Int iAdd   = (params.compID == COMPONENT_Y ? 171 : 256) << (iQBits - 9);

  for (UInt uiBlockPos = 0; uiBlockPos < uiWidth * uiHeight; ++uiBlockPos)
  {
    const TCoeff iLevel   = piCoef[uiBlockPos];
    const Int64  tmpLevel = Int64(std::abs(iLevel)) * (enableScalingLists ? piQuantCoeff[uiBlockPos] : defaultQuantisationCoefficient);
    const TCoeff quantisedMagnitude = TCoeff((tmpLevel + iAdd) >> iQBits);
    if (quantisedMagnitude != 0)
    {
      return true;
    }
  }
  return false;
}

void Quant::dequant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination, const QpParam& cQP)
{
  assert(params.compID < MAX_NUM_COMPONENT);

  const UInt uiWidth                = source.width;
  const UInt uiHeight               = source.height;
  const TCoeff* const piQCoef       = source.buf;
  TCoeff* const piCoef              = destination.buf;
  const UInt uiLog2TrSize           = params.log2TrSize;
  const UInt numSamplesInBlock      = uiWidth * uiHeight;
  const Int maxLog2TrDynamicRange   = params.maxLog2TrDynamicRange;
  const TCoeff transformMinimum     = -(1 << maxLog2TrDynamicRange);
  const TCoeff transformMaximum     =  (1 << maxLog2TrDynamicRange) - 1;
  const Bool enableScalingLists     = getUseScalingList(uiWidth, uiHeight, (params.useTransformSkip != 0));
  const Int scalingListType         = params.scalingListType;
  const Int channelBitDepth         = params.channelBitDepth;

  assert(scalingListType < SCALING_LIST_NUM);
  assert(uiWidth <= m_uiMaxTrSize);

  const Bool bClipTransformShiftTo0 = (params.useTransformSkip != 0) && params.extendedPrecision;
  const Int originalTransformShift  = getTransformShift(channelBitDepth, uiLog2TrSize, maxLog2TrDynamicRange);
  const Int iTransformShift         = bClipTransformShiftTo0 ? std::max<Int>(0, originalTransformShift) : originalTransformShift;

  const Int QP_per = cQP.per;
  const Int QP_rem = cQP.rem;

  const Int rightShift = (IQUANT_SHIFT - (iTransformShift + QP_per)) + (enableScalingLists ? LOG2_SCALING_LIST_NEUTRAL_VALUE : 0);

  if (enableScalingLists)
  {
    const UInt dequantCoefBits     = 1 + IQUANT_SHIFT + SCALING_LIST_BITS;
    const UInt targetInputBitDepth = std::min<UInt>((maxLog2TrDynamicRange + 1), (((sizeof(Intermediate_Int) * 8) + rightShift) - dequantCoefBits));

    const Intermediate_Int inputMinimum = -(1 << (targetInputBitDepth - 1));
    const Intermediate_Int inputMaximum =  (1 << (targetInputBitDepth - 1)) - 1;

    Int* piDequantCoef = getDequantCoeff(scalingListType, QP_rem, uiLog2TrSize - 2);

    if (rightShift > 0)
    {
      const Intermediate_Int iAdd = 1 << (rightShift - 1);
      for (UInt n = 0; n < numSamplesInBlock; ++n)
      {
        const TCoeff clipQCoef = TCoeff(Clip3<Intermediate_Int>(inputMinimum, inputMaximum, piQCoef[n]));
        const Intermediate_Int iCoeffQ = ((Intermediate_Int(clipQCoef) * piDequantCoef[n]) + iAdd) >> rightShift;
        piCoef[n] = TCoeff(Clip3<Intermediate_Int>(transformMinimum, transformMaximum, iCoeffQ));
      }
    }
    else
    {
      const Int leftShift = -rightShift;
      for (UInt n = 0; n < numSamplesInBlock; ++n)
      {
        const TCoeff clipQCoef = TCoeff(Clip3<Intermediate_Int>(inputMinimum, inputMaximum, piQCoef[n]));
        const Intermediate_Int iCoeffQ = (Intermediate_Int(clipQCoef) * piDequantCoef[n]) * (Intermediate_Int(1) << leftShift);
        piCoef[n] = TCoeff(Clip3<Intermediate_Int>(transformMinimum, transformMaximum, iCoeffQ));
      }
    }
  }
  else
  {
    const Int scale     = g_invQuantScales[QP_rem];
    const Int scaleBits = (IQUANT_SHIFT + 1);

    const UInt targetInputBitDepth = std::min<UInt>((maxLog2TrDynamicRange + 1), (((sizeof(Intermediate_Int) * 8) + rightShift) - scaleBits));
    const Intermediate_Int inputMinimum = -(1 << (targetInputBitDepth - 1));
    const Intermediate_Int inputMaximum =  (1 << (targetInputBitDepth - 1)) - 1;

    if (rightShift > 0)
    {
      const Intermediate_Int iAdd = 1 << (rightShift - 1);
      for (UInt n = 0; n < numSamplesInBlock; ++n)
      {
        const TCoeff clipQCoef = TCoeff(Clip3<Intermediate_Int>(inputMinimum, inputMaximum, piQCoef[n]));
        const Intermediate_Int iCoeffQ = (Intermediate_Int(clipQCoef) * scale + iAdd) >> rightShift;
        piCoef[n] = TCoeff(Clip3<Intermediate_Int>(transformMinimum, transformMaximum, iCoeffQ));
      }
    }
    else
    {
      const Int leftShift = -rightShift;
      for (UInt n = 0; n < numSamplesInBlock; ++n)
      {
        const TCoeff clipQCoef = TCoeff(Clip3<Intermediate_Int>(inputMinimum, inputMaximum, piQCoef[n]));
        const Intermediate_Int iCoeffQ = (Intermediate_Int(clipQCoef) * scale) * (Intermediate_Int(1) << leftShift);
        piCoef[n] = TCoeff(Clip3<Intermediate_Int>(transformMinimum, transformMaximum, iCoeffQ));
      }
    }
  }
}

void Quant::setFlatScalingList(const Int maxLog2TrDynamicRange[MAX_NUM_CHANNEL_TYPE], const BitDepths& bitDepths)
{
  const Int minimumQp = 0;
  const Int maximumQp = SCALING_LIST_REM_NUM;

  for (UInt size = 0; size < SCALING_LIST_SIZE_NUM; ++size)
  {
    for (UInt list = 0; list < SCALING_LIST_NUM; ++list)
    {
      for (Int qp = minimumQp; qp < maximumQp; ++qp)
      {
        xsetFlatScalingList(list, size, qp);
        setErrScaleCoeff(list, size, qp, maxLog2TrDynamicRange, bitDepths);
      }
    }
  }
}

void Quant::xsetFlatScalingList(UInt list, UInt size, Int qp)
{
  const UInt num            = g_scalingListSize[size];
  const Int quantScales     = g_quantScales[qp];
  const Int invQuantScales  = g_invQuantScales[qp] << 4;

  Int* quantcoeff   = getQuantCoeff(list, qp, size);
  Int* dequantcoeff = getDequantCoeff(list, qp, size);

  for (UInt i = 0; i < num; ++i)
  {
    *quantcoeff++   = quantScales;
    *dequantcoeff++ = invQuantScales;
  }
}
