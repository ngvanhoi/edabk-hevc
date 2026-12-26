/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "StaticRateEstimator.h"

#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/ContextTables.h"
#include "CommonLib/Rom.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "CommonLib/Slice.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>

namespace
{

constexpr uint32_t kEpBitQ15        = 32768u;
constexpr uint32_t kMaxRqtNodes = 341u;

uint32_t exGolombRemainEpBins(UInt symbol, UInt rParam, bool useLimitedPrefixLength, Int maxLog2TrDynRange)
{
  Int  codeNumber = static_cast<Int>(symbol);
  UInt length     = 0u;

  if (codeNumber < (COEF_REMAIN_BIN_REDUCTION << rParam))
  {
    length = static_cast<UInt>(codeNumber) >> rParam;
    return length + 1u + rParam;
  }
  if (useLimitedPrefixLength)
  {
    const UInt maximumPrefixLength = static_cast<UInt>(32 - (COEF_REMAIN_BIN_REDUCTION + maxLog2TrDynRange));
    UInt       prefixLength        = 0u;
    UInt       suffixLength        = MAX_UINT;
    const UInt codeValue           = (symbol >> rParam) - COEF_REMAIN_BIN_REDUCTION;

    if (codeValue >= ((1u << maximumPrefixLength) - 1u))
    {
      prefixLength = maximumPrefixLength;
      suffixLength = static_cast<UInt>(maxLog2TrDynRange) - rParam;
    }
    else
    {
      while (codeValue > ((2u << prefixLength) - 2u))
      {
        ++prefixLength;
      }
      suffixLength = prefixLength + 1u;
    }

    const UInt totalPrefixLength = prefixLength + COEF_REMAIN_BIN_REDUCTION;
    return totalPrefixLength + suffixLength + rParam;
  }

  length     = rParam;
  codeNumber = codeNumber - (COEF_REMAIN_BIN_REDUCTION << rParam);
  while (codeNumber >= (1 << length))
  {
    codeNumber -= (1 << (length++));
  }
  return (COEF_REMAIN_BIN_REDUCTION + length + 1u - rParam) + length;
}

uint32_t saoMaxUvlcEpBins(UInt code, UInt maxSymbol)
{
  if (maxSymbol == 0u)
  {
    return 0u;
  }
  if (code == 0u)
  {
    return 1u;
  }
  return code + ((maxSymbol > code) ? 1u : 0u);
}

uint32_t qtCbfRateQ15(const StaticRateTable& rt, ChannelType chType, UInt ctx, UInt binVal)
{
  const uint32_t idx = static_cast<uint32_t>(chType) * NUM_QT_CBF_CTX_PER_SET + ctx;
  assert(idx < rt.blockCbpBits.size() && binVal <= 1u);
  return static_cast<uint32_t>(rt.blockCbpBits[idx][binVal]);
}

CCoeffBuf lookupRealCoeff(const std::array<const TCoeff*, MAX_NUM_COMPONENT>& compCoeffs,
                          const RQTNode&                                      node,
                          ComponentID                                         comp)
{
  const TransformBlockSlot& slot = node.tb[comp];
  return CCoeffBuf(compCoeffs[comp] + slot.coeffOffset, static_cast<ptrdiff_t>(slot.tbSize.width), slot.tbSize);
}

void computeChromaEffectiveCbf(const RQTTree&                             tree,
                                 std::array<bool, kMaxRqtNodes>&        cbCbf,
                                 std::array<bool, kMaxRqtNodes>&        crCbf)
{
  const size_t n = tree.nodes.size();
  assert(n <= kMaxRqtNodes);
  for (size_t i = n; i > 0; --i)
  {
    const size_t   idx  = i - 1u;
    const RQTNode& node = tree.nodes[idx];
    if (node.tb[COMPONENT_Cb].present)
    {
      cbCbf[idx] = node.tb[COMPONENT_Cb].cbf;
    }
    else if (node.isSplit)
    {
      bool any = false;
      for (int16_t c : node.childIdx)
      {
        if (c >= 0)
        {
          any = any || cbCbf[static_cast<size_t>(c)];
        }
      }
      cbCbf[idx] = any;
    }
    else
    {
      cbCbf[idx] = false;
    }

    if (node.tb[COMPONENT_Cr].present)
    {
      crCbf[idx] = node.tb[COMPONENT_Cr].cbf;
    }
    else if (node.isSplit)
    {
      bool any = false;
      for (int16_t c : node.childIdx)
      {
        if (c >= 0)
        {
          any = any || crCbf[static_cast<size_t>(c)];
        }
      }
      crCbf[idx] = any;
    }
    else
    {
      crCbf[idx] = false;
    }
  }
}

} // namespace

namespace StaticRateEstimator
{

uint32_t estimateSplitFlagFracBits(const StaticRateTable& rt, bool splitFlag, UInt ctx)
{
  assert(ctx < NUM_SPLIT_FLAG_CTX);
  return static_cast<uint32_t>(rt.splitFlagBits[ctx][splitFlag ? 1u : 0u]);
}

uint32_t estimateLumaModeFracBits(const StaticRateTable& rt, UInt mode, const Int mpm[NUM_MOST_PROBABLE_MODES])
{
  static_assert(NUM_MOST_PROBABLE_MODES == 3, "Expected 3 MPM candidates in HEVC");
  Int predIdx = -1;
  for (Int i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
  {
    if (static_cast<Int>(mode) == mpm[i])
    {
      predIdx = i;
    }
  }
  if (predIdx >= 0)
  {
    const uint32_t epBins = (predIdx == 0) ? 1u : 2u;
    return static_cast<uint32_t>(rt.intraLumaPredModeBits[1]) + epBins * kEpBitQ15;
  }
  return static_cast<uint32_t>(rt.intraLumaPredModeBits[0]) + 5u * kEpBitQ15;
}

uint32_t estimateChromaModeFracBits(const StaticRateTable& rt, UInt chromaIntraMode)
{
  const bool explicitChroma = (chromaIntraMode != DM_CHROMA_IDX);
  uint32_t   bits           = static_cast<uint32_t>(rt.intraChromaPredModeBits[explicitChroma ? 1u : 0u]);
  if (explicitChroma)
  {
    bits += 2u * kEpBitQ15;
  }
  return bits;
}

bool findLastSigCoeffAndMarkGroups(const TCoeff*                    coeff,
                                   UInt                             totalCoeffs,
                                   UInt                             log2BlockWidth,
                                   const TUEntropyCodingParameters& codingParameters,
                                   Int&                             outScanPosLast,
                                   Int&                             outPosLast,
                                   UInt                             outSigCoeffGroupFlag[MLS_GRP_NUM])
{
  UInt numSig = 0u;
  for (UInt i = 0u; i < totalCoeffs; ++i)
  {
    numSig += (coeff[i] != 0) ? 1u : 0u;
  }
  if (numSig == 0u)
  {
    return false;
  }

  Int scanPosLast = -1;
  Int posLast     = 0;
  do
  {
    posLast = static_cast<Int>(codingParameters.scan[++scanPosLast]);
    if (coeff[posLast] != 0)
    {
      const UInt posY   = static_cast<UInt>(posLast) >> log2BlockWidth;
      const UInt posX   = static_cast<UInt>(posLast) - (posY << log2BlockWidth);
      const UInt blkIdx = codingParameters.widthInGroups * (posY >> MLS_CG_LOG2_HEIGHT) + (posX >> MLS_CG_LOG2_WIDTH);
      outSigCoeffGroupFlag[blkIdx] = 1u;
      --numSig;
    }
  } while (numSig > 0u);

  outScanPosLast = scanPosLast;
  outPosLast     = posLast;
  return true;
}

uint32_t estimateCoeffLevelsFracBits(const StaticRateTable&            rt,
                                     const TCoeff*                    coeff,
                                     UInt                             width,
                                     UInt                             height,
                                     ComponentID                      compID,
                                     const Slice&                     slice,
                                     const TUEntropyCodingParameters& codingParameters,
                                     bool                             beValid)
{
  const UInt totalCoeffs    = width * height;
  const UInt log2BlockWidth = static_cast<UInt>(g_aucConvertToBit[width]) + 2u;
  Int        scanPosLast    = -1;
  Int        posLast        = 0;
  UInt       sigCoeffGroupFlag[MLS_GRP_NUM]{};
  if (!findLastSigCoeffAndMarkGroups(coeff, totalCoeffs, log2BlockWidth, codingParameters,
                                     scanPosLast, posLast, sigCoeffGroupFlag))
  {
    return 0u;
  }

  const ChannelType chType            = toChannelType(compID);
  const UInt        log2BlockHeight   = static_cast<UInt>(g_aucConvertToBit[height]) + 2u;
  const UInt        sizeIdx           = log2BlockWidth - 2u;
  const bool        extendedPrecision = slice.sps.extendedPrecision;
  const Int         maxLog2TrDynRange = slice.sps.maxLog2TrDynamicRange[chType];
  assert(width == height && sizeIdx < StaticRateTable::kNumTuSizeLevels);

  UInt posLastY = static_cast<UInt>(posLast) >> log2BlockWidth;
  UInt posLastX = static_cast<UInt>(posLast) - (posLastY << log2BlockWidth);
  if (codingParameters.scanType == SCAN_VER)
  {
    std::swap(posLastX, posLastY);
  }

  const UInt groupIdxX = g_uiGroupIdx[posLastX];
  const UInt groupIdxY = g_uiGroupIdx[posLastY];
  uint32_t   bits =
    static_cast<uint32_t>(rt.lastXBits[sizeIdx][chType][groupIdxX] + rt.lastYBits[sizeIdx][chType][groupIdxY]);
  if (groupIdxX > 3u)
  {
    bits += ((groupIdxX - 2u) >> 1) * kEpBitQ15;
  }
  if (groupIdxY > 3u)
  {
    bits += ((groupIdxY - 2u) >> 1) * kEpBitQ15;
  }

  const UInt baseSigCtx = getSignificanceMapContextOffset(compID);
  const Int  lastSet    = scanPosLast >> MLS_CG_SIZE;

  UInt c1         = 1u;
  Int  scanPosSig = scanPosLast;

  for (Int subSet = lastSet; subSet >= 0; --subSet)
  {
    Int       numNonZero     = 0;
    const Int subPos         = subSet << MLS_CG_SIZE;
    UInt      goRiceParam    = 0u;
    Int       absCoeff[1 << MLS_CG_SIZE]{};
    Int       lastNZPosInCG  = -1;
    Int       firstNZPosInCG = 1 << MLS_CG_SIZE;
    bool      escapeInGroup  = false;

    if (scanPosSig == scanPosLast)
    {
      absCoeff[0]    = static_cast<Int>(std::abs(coeff[posLast]));
      numNonZero     = 1;
      lastNZPosInCG  = scanPosSig;
      firstNZPosInCG = scanPosSig;
      --scanPosSig;
    }

    assert((1u << sizeIdx) == codingParameters.widthInGroups);
    const Int cgBlkPos = static_cast<Int>(codingParameters.scanCG[subSet]);
    const Int cgPosY   = cgBlkPos >> static_cast<Int>(sizeIdx);
    const Int cgPosX   = cgBlkPos & static_cast<Int>((1u << sizeIdx) - 1u);

    if (subSet == lastSet || subSet == 0)
    {
      sigCoeffGroupFlag[cgBlkPos] = 1u;
    }
    else
    {
      const UInt sigCoeffGroup = (sigCoeffGroupFlag[cgBlkPos] != 0u) ? 1u : 0u;
      const UInt ctxSig        = getSigCoeffGroupCtxInc(sigCoeffGroupFlag, static_cast<UInt>(cgPosX),
                                                        static_cast<UInt>(cgPosY), codingParameters.widthInGroups,
                                                        codingParameters.heightInGroups);
      bits += static_cast<uint32_t>(rt.sigCoeffGroupBits[chType][ctxSig][sigCoeffGroup]);
    }

    if (sigCoeffGroupFlag[cgBlkPos] != 0u)
    {
      const Int patternSigCtx = calcPatternSigCtx(sigCoeffGroupFlag, static_cast<UInt>(cgPosX),
                                                  static_cast<UInt>(cgPosY), codingParameters.widthInGroups,
                                                  codingParameters.heightInGroups);

      for (; scanPosSig >= subPos; --scanPosSig)
      {
        const UInt blkPos = codingParameters.scan[scanPosSig];
        const UInt sig    = (coeff[blkPos] != 0) ? 1u : 0u;
        if (scanPosSig > subPos || subSet == 0 || numNonZero > 0)
        {
          const Int ctxSig = getSigCtxInc(patternSigCtx, codingParameters, scanPosSig,
                                          static_cast<Int>(log2BlockWidth), static_cast<Int>(log2BlockHeight), chType);
          bits += static_cast<uint32_t>(rt.sigFlagBits[baseSigCtx + static_cast<UInt>(ctxSig)][sig]);
        }
        if (sig != 0u)
        {
          absCoeff[numNonZero] = static_cast<Int>(std::abs(coeff[blkPos]));
          ++numNonZero;
          if (lastNZPosInCG == -1)
          {
            lastNZPosInCG = scanPosSig;
          }
          firstNZPosInCG = scanPosSig;
        }
      }
    }
    else
    {
      scanPosSig = subPos - 1;
    }

    if (numNonZero > 0)
    {
      const bool signHidden = (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD);
      const UInt ctxSet     = getContextSetIndex(compID, static_cast<UInt>(subSet), (c1 == 0u));
      c1                    = 1u;

      const UInt oneBaseIdx = NUM_ONE_FLAG_CTX_PER_SET * ctxSet;
      const Int  numC1Flag  = std::min(numNonZero, C1FLAG_NUMBER);
      Int        firstC2Idx = -1;

      for (Int idx = 0; idx < numC1Flag; ++idx)
      {
        const UInt symbol = (absCoeff[idx] > 1) ? 1u : 0u;
        bits += static_cast<uint32_t>(rt.greaterOneBits[oneBaseIdx + c1][symbol]);
        if (symbol != 0u)
        {
          c1 = 0u;
          if (firstC2Idx == -1)
          {
            firstC2Idx = idx;
          }
          else
          {
            escapeInGroup = true;
          }
        }
        else if (c1 < 3u && c1 > 0u)
        {
          ++c1;
        }
      }

      if (c1 == 0u && firstC2Idx != -1)
      {
        const UInt absCtxIdx = NUM_ABS_FLAG_CTX_PER_SET * ctxSet;
        const UInt symbol    = (absCoeff[firstC2Idx] > 2) ? 1u : 0u;
        bits += static_cast<uint32_t>(rt.levelAbsBits[absCtxIdx][symbol]);
        if (symbol != 0u)
        {
          escapeInGroup = true;
        }
      }

      escapeInGroup = escapeInGroup || (numNonZero > C1FLAG_NUMBER);

      const Int numSignBins = (beValid && signHidden) ? (numNonZero - 1) : numNonZero;
      bits += static_cast<uint32_t>(numSignBins) * kEpBitQ15;

      Int firstCoeff2 = 1;
      if (escapeInGroup)
      {
        for (Int idx = 0; idx < numNonZero; ++idx)
        {
          const UInt baseLevel = (idx < C1FLAG_NUMBER) ? static_cast<UInt>(2 + firstCoeff2) : 1u;
          if (static_cast<UInt>(absCoeff[idx]) >= baseLevel)
          {
            const UInt escapeCodeValue = static_cast<UInt>(absCoeff[idx]) - baseLevel;
            bits += exGolombRemainEpBins(escapeCodeValue, goRiceParam, extendedPrecision, maxLog2TrDynRange) * kEpBitQ15;

            if (absCoeff[idx] > (3 << goRiceParam))
            {
              goRiceParam = std::min<UInt>(goRiceParam + 1u, 4u);
            }
          }
          if (absCoeff[idx] >= 2)
          {
            firstCoeff2 = 0;
          }
        }
      }
    }
  }

  return bits;
}

uint32_t estimateTransformBlockFracBits(const StaticRateTable& rt,
                                        const CodingUnit&     cu,
                                        Position              lumaPos,
                                        ComponentID           comp,
                                        bool                  transformSkip,
                                        CCoeffBuf             coeff,
                                        const Slice&          slice)
{
  uint32_t bits = 0u;
  if (slice.pps.useTransformSkip && coeff.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize))
  {
    const ChannelType chType = toChannelType(comp);
    bits += static_cast<uint32_t>(rt.transformSkipBits[chType][transformSkip ? 1u : 0u]);
  }

  const UInt mode = isLuma(comp) ? cu.puAtLuma(lumaPos).lumaIntraMode : cu.resolvedChromaDir();
  TUEntropyCodingParameters params;
  getTUEntropyCodingParameters(params, coeff.width, coeff.height, comp,
                               deriveIntraScanType(coeff.width, comp, static_cast<Int>(mode)), false);
  assert(coeff.stride == coeff.width);
  bits += estimateCoeffLevelsFracBits(rt, coeff.buf, coeff.width, coeff.height, comp, slice, params,
                                      slice.pps.signDataHidingEnabled);
  return bits;
}

uint32_t estimateIntraSubtreeFracBits(const StaticRateTable&                              rt,
                                      const CodingUnit&                                  cu,
                                      const Slice&                                       slice,
                                      bool                                               includeLuma,
                                      bool                                               includeChroma,
                                      bool                                               codePartSize,
                                      Int                                                singleLumaPuIdx,
                                      const Int                                          lumaPred[NUM_MOST_PROBABLE_MODES],
                                      const std::array<const TCoeff*, MAX_NUM_COMPONENT>& compCoeffs)
{
  uint32_t bits = 0u;

  if (includeLuma)
  {
    if (codePartSize && cu.cuDepth == slice.sps.log2DiffMaxMinCodingBlockSize)
    {
      bits += static_cast<uint32_t>(rt.partSizeBits[(cu.partSize == SIZE_2Nx2N) ? 1u : 0u]);
    }
    if (singleLumaPuIdx >= 0)
    {
      bits += estimateLumaModeFracBits(rt, cu.pus[static_cast<size_t>(singleLumaPuIdx)].lumaIntraMode, lumaPred);
    }
  }
  if (includeChroma && codePartSize)
  {
    bits += estimateChromaModeFracBits(rt, cu.chromaIntraMode);
  }

  std::array<bool, kMaxRqtNodes> cbEffCbf{};
  std::array<bool, kMaxRqtNodes> crEffCbf{};
  if (includeChroma)
  {
    computeChromaEffectiveCbf(cu.rqt, cbEffCbf, crEffCbf);
  }

  // Subdiv & CBF flags (flat non-recursive scan matching pre-order tree order).
  const size_t numNodes = cu.rqt.nodes.size();
  for (size_t idx = 0; idx < numNodes; ++idx)
  {
    const RQTNode& node = cu.rqt.nodes[idx];
    if (includeLuma && node.splitSignaled)
    {
      const UInt ctx = 5u - (static_cast<UInt>(g_aucConvertToBit[node.lumaArea.width]) + 2u);
      assert(ctx < NUM_TRANS_SUBDIV_FLAG_CTX);
      bits += static_cast<uint32_t>(rt.transSubdivFlagBits[ctx][node.isSplit ? 1u : 0u]);
    }
    if (includeChroma && node.lumaArea.width >= 8u)
    {
      if (node.trDepth == 0u || cbEffCbf[static_cast<size_t>(node.parentIdx)])
      {
        bits += qtCbfRateQ15(rt, CHANNEL_TYPE_CHROMA, node.trDepth, cbEffCbf[idx] ? 1u : 0u);
      }
      if (node.trDepth == 0u || crEffCbf[static_cast<size_t>(node.parentIdx)])
      {
        bits += qtCbfRateQ15(rt, CHANNEL_TYPE_CHROMA, node.trDepth, crEffCbf[idx] ? 1u : 0u);
      }
    }
    if (!node.isSplit && includeLuma)
    {
      bits += qtCbfRateQ15(rt, CHANNEL_TYPE_LUMA, (node.trDepth == 0u) ? 1u : 0u, node.tb[COMPONENT_Y].cbf ? 1u : 0u);
    }
  }

  // Coefficient levels.
  for (size_t idx = 0; idx < numNodes; ++idx)
  {
    const RQTNode& node = cu.rqt.nodes[idx];
    if (includeLuma && !node.isSplit)
    {
      const auto& slot = node.tb[COMPONENT_Y];
      if (slot.present && slot.cbf)
      {
        bits += estimateTransformBlockFracBits(rt, cu, node.lumaArea.pos(), COMPONENT_Y, slot.transformSkip,
                                               lookupRealCoeff(compCoeffs, node, COMPONENT_Y), slice);
      }
    }
    if (includeChroma)
    {
      for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
      {
        const auto& slot = node.tb[comp];
        if (slot.present && slot.cbf)
        {
          bits += estimateTransformBlockFracBits(rt, cu, node.lumaArea.pos(), comp, slot.transformSkip,
                                                 lookupRealCoeff(compCoeffs, node, comp), slice);
        }
      }
    }
  }

  return bits;
}

uint32_t estimateIntraChromaBlockFracBits(const StaticRateTable& rt,
                                          const CodingUnit&     cu,
                                          ComponentID           comp,
                                          bool                  cbf,
                                          bool                  transformSkip,
                                          CCoeffBuf             coeff,
                                          const Slice&          slice)
{
  if (!cbf)
  {
    return 0u;
  }
  return estimateTransformBlockFracBits(rt, cu, cu.lumaArea.pos(), comp, transformSkip, coeff, slice);
}

uint32_t estimateIntraCuFracBits(const StaticRateTable&                              rt,
                                 const CodingUnit&                                  cu,
                                 const Slice&                                       slice,
                                 const Int                                          lumaPreds[4][NUM_MOST_PROBABLE_MODES],
                                 const std::array<const TCoeff*, MAX_NUM_COMPONENT>& compCoeffs)
{
  uint32_t bits = 0u;
  if (cu.cuDepth == slice.sps.log2DiffMaxMinCodingBlockSize)
  {
    bits += static_cast<uint32_t>(rt.partSizeBits[(cu.partSize == SIZE_2Nx2N) ? 1u : 0u]);
  }
  for (UInt j = 0; j < cu.numPUs; ++j)
  {
    bits += estimateLumaModeFracBits(rt, cu.pus[j].lumaIntraMode, lumaPreds[j]);
  }
  bits += estimateChromaModeFracBits(rt, cu.chromaIntraMode);
  bits += estimateIntraSubtreeFracBits(rt, cu, slice, true, true, false, -1, lumaPreds[0], compCoeffs);
  return bits;
}

uint32_t estimateSaoOffsetFracBits(const StaticRateTable& rt,
                                   ComponentID           compIdx,
                                   const SAOOffset&      ctbParam,
                                   bool                  sliceEnabled,
                                   Int                   channelBitDepth)
{
  if (!sliceEnabled)
  {
    return 0u;
  }

  uint32_t   bits                = 0u;
  const bool isFirstCompOfChType = (getFirstComponentOfChannel(toChannelType(compIdx)) == compIdx);
  if (isFirstCompOfChType)
  {
    if (ctbParam.modeIdc == SAO_MODE_OFF)
    {
      bits += static_cast<uint32_t>(rt.saoTypeIdxBits[0]);
    }
    else
    {
      bits += static_cast<uint32_t>(rt.saoTypeIdxBits[1]) + kEpBitQ15;
    }
  }

  if (ctbParam.modeIdc == SAO_MODE_NEW)
  {
    const Int numClasses = (ctbParam.typeIdc == SAO_TYPE_BO) ? 4 : NUM_SAO_EO_CLASSES;
    Int       offset[4]{};
    Int       k = 0;
    for (Int i = 0; i < numClasses; ++i)
    {
      if (ctbParam.typeIdc != SAO_TYPE_BO && i == SAO_CLASS_EO_PLAIN)
      {
        continue;
      }
      const Int classIdx = (ctbParam.typeIdc == SAO_TYPE_BO)
                             ? ((ctbParam.typeAuxInfo + i) % NUM_SAO_BO_CLASSES)
                             : i;
      offset[k++]        = ctbParam.offset[classIdx];
    }

    const UInt maxOffsetQVal = static_cast<UInt>(SampleAdaptiveOffset::getMaxOffsetQVal(channelBitDepth));
    for (Int i = 0; i < 4; ++i)
    {
      const UInt absOff = static_cast<UInt>((offset[i] < 0) ? -offset[i] : offset[i]);
      bits += saoMaxUvlcEpBins(absOff, maxOffsetQVal) * kEpBitQ15;
    }

    if (ctbParam.typeIdc == SAO_TYPE_BO)
    {
      for (Int i = 0; i < 4; ++i)
      {
        if (offset[i] != 0)
        {
          bits += kEpBitQ15;
        }
      }
      bits += static_cast<uint32_t>(NUM_SAO_BO_CLASSES_LOG2) * kEpBitQ15;
    }
    else if (isFirstCompOfChType)
    {
      bits += static_cast<uint32_t>(NUM_SAO_EO_TYPES_LOG2) * kEpBitQ15;
    }
  }

  return bits;
}

uint32_t estimateSaoBlkParamFracBits(const StaticRateTable& rt,
                                     const SAOBlkParam&    saoBlkParam,
                                     const BitDepths&      bitDepths,
                                     const Bool*           sliceEnabled,
                                     bool                  leftMergeAvail,
                                     bool                  aboveMergeAvail,
                                     bool                  onlyEstMergeInfo)
{
  uint32_t bits         = 0u;
  bool     isLeftMerge  = false;
  bool     isAboveMerge = false;

  if (leftMergeAvail)
  {
    isLeftMerge = (saoBlkParam[COMPONENT_Y].modeIdc == SAO_MODE_MERGE) &&
                  (saoBlkParam[COMPONENT_Y].typeIdc == SAO_MERGE_LEFT);
    bits += static_cast<uint32_t>(rt.saoMergeBits[isLeftMerge ? 1u : 0u]);
  }
  if (aboveMergeAvail && !isLeftMerge)
  {
    isAboveMerge = (saoBlkParam[COMPONENT_Y].modeIdc == SAO_MODE_MERGE) &&
                   (saoBlkParam[COMPONENT_Y].typeIdc == SAO_MERGE_ABOVE);
    bits += static_cast<uint32_t>(rt.saoMergeBits[isAboveMerge ? 1u : 0u]);
  }
  if (onlyEstMergeInfo)
  {
    return bits;
  }

  if (!isLeftMerge && !isAboveMerge)
  {
    for (UInt comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
    {
      const ComponentID compID = ComponentID(comp);
      bits += estimateSaoOffsetFracBits(rt, compID, saoBlkParam[compID], sliceEnabled[compID] != 0,
                                        bitDepths.recon[toChannelType(compID)]);
    }
  }

  return bits;
}

uint32_t countCoeffLevelsBins(const TCoeff*                    coeff,
                              UInt                             width,
                              UInt                             height,
                              ComponentID                      compID,
                              const Slice&                     slice,
                              const TUEntropyCodingParameters& codingParameters,
                              bool                             beValid)
{
  const UInt totalCoeffs    = width * height;
  const UInt log2BlockWidth = static_cast<UInt>(g_aucConvertToBit[width]) + 2u;
  Int        scanPosLast    = -1;
  Int        posLast        = 0;
  UInt       sigCoeffGroupFlag[MLS_GRP_NUM]{};
  if (!findLastSigCoeffAndMarkGroups(coeff, totalCoeffs, log2BlockWidth, codingParameters,
                                     scanPosLast, posLast, sigCoeffGroupFlag))
  {
    return 0u;
  }

  const ChannelType chType            = toChannelType(compID);
  const bool        extendedPrecision = slice.sps.extendedPrecision;
  const bool        alignCabacBypass  = slice.sps.cabacBypassAlignment;
  const Int         maxLog2TrDynRange = slice.sps.maxLog2TrDynamicRange[chType];

  UInt posLastY = static_cast<UInt>(posLast) >> log2BlockWidth;
  UInt posLastX = static_cast<UInt>(posLast) - (posLastY << log2BlockWidth);
  UInt trW      = width;
  UInt trH      = height;
  if (codingParameters.scanType == SCAN_VER)
  {
    std::swap(posLastX, posLastY);
    std::swap(trW, trH);
  }

  const UInt groupIdxX = g_uiGroupIdx[posLastX];
  const UInt groupIdxY = g_uiGroupIdx[posLastY];
  uint32_t   bins      = 0u;

  bins += groupIdxX + ((groupIdxX < g_uiGroupIdx[trW - 1u]) ? 1u : 0u);
  bins += groupIdxY + ((groupIdxY < g_uiGroupIdx[trH - 1u]) ? 1u : 0u);
  if (groupIdxX > 3u)
  {
    bins += (groupIdxX - 2u) >> 1;
  }
  if (groupIdxY > 3u)
  {
    bins += (groupIdxY - 2u) >> 1;
  }

  const Int lastSet    = scanPosLast >> MLS_CG_SIZE;
  UInt      c1         = 1u;
  Int       scanPosSig = scanPosLast;

  for (Int subSet = lastSet; subSet >= 0; --subSet)
  {
    Int       numNonZero     = 0;
    const Int subPos         = subSet << MLS_CG_SIZE;
    UInt      goRiceParam    = 0u;
    Int       absCoeff[1 << MLS_CG_SIZE]{};
    Int       lastNZPosInCG  = -1;
    Int       firstNZPosInCG = 1 << MLS_CG_SIZE;
    bool      escapeInGroup  = false;

    if (scanPosSig == scanPosLast)
    {
      const TCoeff v = coeff[posLast];
      absCoeff[0]    = (v < 0) ? -static_cast<Int>(v) : static_cast<Int>(v);
      numNonZero     = 1;
      lastNZPosInCG  = scanPosSig;
      firstNZPosInCG = scanPosSig;
      --scanPosSig;
    }

    const Int cgBlkPos = static_cast<Int>(codingParameters.scanCG[subSet]);
    if (subSet == lastSet || subSet == 0)
    {
      sigCoeffGroupFlag[cgBlkPos] = 1u;
    }
    else
    {
      ++bins;
    }

    if (sigCoeffGroupFlag[cgBlkPos] != 0u)
    {
      for (; scanPosSig >= subPos; --scanPosSig)
      {
        const UInt   blkPos = codingParameters.scan[scanPosSig];
        const TCoeff v      = coeff[blkPos];
        const UInt   sig    = (v != 0) ? 1u : 0u;
        if (scanPosSig > subPos || subSet == 0 || numNonZero > 0)
        {
          ++bins;
        }
        if (sig != 0u)
        {
          absCoeff[numNonZero] = (v < 0) ? -static_cast<Int>(v) : static_cast<Int>(v);
          ++numNonZero;
          if (lastNZPosInCG == -1)
          {
            lastNZPosInCG = scanPosSig;
          }
          firstNZPosInCG = scanPosSig;
        }
      }
    }
    else
    {
      scanPosSig = subPos - 1;
    }

    if (numNonZero > 0)
    {
      const bool signHidden = (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD);
      c1                    = 1u;

      const Int numC1Flag  = std::min(numNonZero, C1FLAG_NUMBER);
      Int       firstC2Idx = -1;

      for (Int idx = 0; idx < numC1Flag; ++idx)
      {
        ++bins;
        if (absCoeff[idx] > 1)
        {
          c1 = 0u;
          if (firstC2Idx == -1)
          {
            firstC2Idx = idx;
          }
          else
          {
            escapeInGroup = true;
          }
        }
        else if (c1 < 3u && c1 > 0u)
        {
          ++c1;
        }
      }

      if (c1 == 0u && firstC2Idx != -1)
      {
        ++bins;
        if (absCoeff[firstC2Idx] > 2)
        {
          escapeInGroup = true;
        }
      }

      escapeInGroup = escapeInGroup || (numNonZero > C1FLAG_NUMBER);

      if (escapeInGroup && alignCabacBypass)
      {
        ++bins;
      }

      bins += static_cast<uint32_t>((beValid && signHidden) ? (numNonZero - 1) : numNonZero);

      Int firstCoeff2 = 1;
      if (escapeInGroup)
      {
        for (Int idx = 0; idx < numNonZero; ++idx)
        {
          const UInt baseLevel = (idx < C1FLAG_NUMBER) ? static_cast<UInt>(2 + firstCoeff2) : 1u;
          if (static_cast<UInt>(absCoeff[idx]) >= baseLevel)
          {
            const UInt escapeCodeValue = static_cast<UInt>(absCoeff[idx]) - baseLevel;
            bins += exGolombRemainEpBins(escapeCodeValue, goRiceParam, extendedPrecision, maxLog2TrDynRange);
            if (absCoeff[idx] > (3 << goRiceParam))
            {
              goRiceParam = std::min<UInt>(goRiceParam + 1u, 4u);
            }
          }
          if (absCoeff[idx] >= 2)
          {
            firstCoeff2 = 0;
          }
        }
      }
    }
  }

  return bins;
}

uint32_t countTransformTreeHeaderBins(const RQTNode* nodes, uint16_t numNodes)
{
  if (nodes == nullptr || numNodes == 0u)
  {
    return 0u;
  }
  assert(numNodes <= kMaxRqtNodes);

  std::array<bool, kMaxRqtNodes> cbCbf{};
  std::array<bool, kMaxRqtNodes> crCbf{};
  for (uint32_t i = numNodes; i > 0u; --i)
  {
    const uint32_t idx  = i - 1u;
    const RQTNode& node = nodes[idx];
    if (node.tb[COMPONENT_Cb].present)
    {
      cbCbf[idx] = node.tb[COMPONENT_Cb].cbf;
    }
    else if (node.isSplit)
    {
      bool any = false;
      for (int16_t c : node.childIdx)
      {
        if (c >= 0 && static_cast<uint32_t>(c) < numNodes)
        {
          any = any || cbCbf[static_cast<size_t>(c)];
        }
      }
      cbCbf[idx] = any;
    }
    if (node.tb[COMPONENT_Cr].present)
    {
      crCbf[idx] = node.tb[COMPONENT_Cr].cbf;
    }
    else if (node.isSplit)
    {
      bool any = false;
      for (int16_t c : node.childIdx)
      {
        if (c >= 0 && static_cast<uint32_t>(c) < numNodes)
        {
          any = any || crCbf[static_cast<size_t>(c)];
        }
      }
      crCbf[idx] = any;
    }
  }

  uint32_t            bins = 0u;
  std::array<int, 32> stack{};
  size_t              sp = 0u;
  stack[sp++]            = 0;

  while (sp > 0u)
  {
    const int      nodeIdx = stack[--sp];
    const RQTNode& node    = nodes[static_cast<size_t>(nodeIdx)];
    if (node.splitSignaled)
    {
      ++bins;
    }
    if (node.lumaArea.width >= 8u)
    {
      if (node.parentIdx < 0 || cbCbf[static_cast<size_t>(node.parentIdx)])
      {
        ++bins;
      }
      if (node.parentIdx < 0 || crCbf[static_cast<size_t>(node.parentIdx)])
      {
        ++bins;
      }
    }
    if (node.isSplit)
    {
      assert(sp + 4u <= stack.size());
      for (int c = 3; c >= 0; --c)
      {
        stack[sp++] = node.childIdx[static_cast<size_t>(c)];
      }
    }
    else
    {
      ++bins; // luma cbf
    }
  }

  return bins;
}

} // namespace StaticRateEstimator
