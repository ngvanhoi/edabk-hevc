/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncSampleAdaptiveOffset.h"

#include "CommonLib/ChromaFormat.h"
#include "CommonLib/Picture.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Slice.h"
#include "StaticRateEstimator.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace
{

inline Int saoStatSgn(Int val)
{
  return (0 < val) - (val < 0);
}

inline Double xRoundIbdi2(Int bitDepth, Double x)
{
  return (x > 0) ? static_cast<Int>((static_cast<Int>(x) + (1 << (bitDepth - 8 - 1))) / (1 << (bitDepth - 8)))
                 : static_cast<Int>((static_cast<Int>(x) - (1 << (bitDepth - 8 - 1))) / (1 << (bitDepth - 8)));
}

inline Double xRoundIbdi(Int bitDepth, Double x)
{
  return (bitDepth > 8) ? xRoundIbdi2(bitDepth, x) : ((x >= 0) ? static_cast<Int>(x + 0.5) : static_cast<Int>(x - 0.5));
}

inline Int roundDivInt64(Int64 num, Int64 den)
{
  assert(den > 0);
  if (num >= 0)
  {
    return static_cast<Int>((num * 2 + den) / (den * 2));
  }
  return -static_cast<Int>(((-num) * 2 + den) / (den * 2));
}

inline int64_t saoFracBitsCostQ16(uint32_t fracBitsQ15, int64_t lambdaQ16)
{
  assert(lambdaQ16 >= 0);
  const uint64_t cost =
    (static_cast<uint64_t>(fracBitsQ15) * static_cast<uint64_t>(lambdaQ16) + 16384ull) >> 15;
  return static_cast<int64_t>(cost);
}

constexpr int64_t kMaxSaoFixedPointCost = std::numeric_limits<int64_t>::max() / 4;

inline Int saoOffsetStepLog2(Int channelBitDepth)
{
  return (channelBitDepth > SampleAdaptiveOffset::MaxSaoTruncatedBitDepth)
           ? (channelBitDepth - SampleAdaptiveOffset::MaxSaoTruncatedBitDepth)
           : 0;
}

void invertQuantOffsetsStatic(Int        channelBitDepth,
                              Int        typeIdc,
                              Int        typeAuxInfo,
                              Int*       dstOffsets,
                              const Int* srcOffsets)
{
  Int codedOffset[MAX_NUM_SAO_CLASSES];
  std::memcpy(codedOffset, srcOffsets, sizeof(Int) * MAX_NUM_SAO_CLASSES);
  std::memset(dstOffsets, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);

  const Int step = 1 << saoOffsetStepLog2(channelBitDepth);
  if (typeIdc == SAO_TYPE_START_BO)
  {
    for (Int i = 0; i < 4; ++i)
    {
      const Int band   = (typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
      dstOffsets[band] = codedOffset[band] * step;
    }
  }
  else
  {
    for (Int i = 0; i < NUM_SAO_EO_CLASSES; ++i)
    {
      dstOffsets[i] = codedOffset[i] * step;
    }
    assert(dstOffsets[SAO_CLASS_EO_PLAIN] == 0);
  }
}

Int64 getSaoDistortionStatic(Int                typeIdc,
                             Int                typeAuxInfo,
                             const Int*         invQuantOffset,
                             const SaoStatData& statData)
{
  Int64 dist = 0;
  switch (typeIdc)
  {
  case SAO_TYPE_EO_0:
  case SAO_TYPE_EO_90:
  case SAO_TYPE_EO_135:
  case SAO_TYPE_EO_45:
    for (Int offsetIdx = 0; offsetIdx < NUM_SAO_EO_CLASSES; ++offsetIdx)
    {
      const Int offset = invQuantOffset[offsetIdx];
      dist += statData.count[offsetIdx] * offset * offset - statData.diff[offsetIdx] * offset * 2;
    }
    break;
  case SAO_TYPE_BO:
    for (Int offsetIdx = typeAuxInfo; offsetIdx < typeAuxInfo + 4; ++offsetIdx)
    {
      const Int bandIdx = offsetIdx % NUM_SAO_BO_CLASSES;
      const Int offset  = invQuantOffset[bandIdx];
      dist += statData.count[bandIdx] * offset * offset - statData.diff[bandIdx] * offset * 2;
    }
    break;
  default:
    assert(false && "Unsupported SAO type");
    break;
  }
  return dist;
}

inline void getSaoSkipLines(ComponentID compIdx, bool isPreDBFSamplesUsed, Int skipR[NUM_SAO_NEW_TYPES], Int skipB[NUM_SAO_NEW_TYPES])
{
  const bool isLum = isLuma(compIdx);
  for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
  {
    skipR[typeIdc] = isLum ? 5 : 3;
    skipB[typeIdc] = isLum ? 4 : 2;
    if (isPreDBFSamplesUsed)
    {
      switch (typeIdc)
      {
      case SAO_TYPE_EO_0:
        skipR[typeIdc] = isLum ? 5 : 3;
        skipB[typeIdc] = isLum ? 3 : 1;
        break;
      case SAO_TYPE_EO_90:
        skipR[typeIdc] = isLum ? 4 : 2;
        skipB[typeIdc] = isLum ? 4 : 2;
        break;
      case SAO_TYPE_EO_135:
      case SAO_TYPE_EO_45:
        skipR[typeIdc] = isLum ? 5 : 3;
        skipB[typeIdc] = isLum ? 4 : 2;
        break;
      case SAO_TYPE_BO:
        skipR[typeIdc] = isLum ? 4 : 2;
        skipB[typeIdc] = isLum ? 3 : 1;
        break;
      default:
        assert(false && "Unsupported SAO type");
        break;
      }
    }
  }
}

void accumulatePostDbfStatsCtu(ComponentID             compIdx,
                               Int                     channelBitDepth,
                               Int                     width,
                               Int                     height,
                               const Pel*              srcLine0,
                               ptrdiff_t               srcStride,
                               const Pel*              orgLine0,
                               ptrdiff_t               orgStride,
                               const SaoBoundaryAvail& avail,
                               bool                    deferRight,
                               bool                    deferBelow,
                               const Int               skipLinesR[NUM_SAO_NEW_TYPES],
                               const Int               skipLinesB[NUM_SAO_NEW_TYPES],
                               std::array<SaoStatData, NUM_SAO_NEW_TYPES>& outStats,
                               std::array<SChar, MAX_CU_SIZE + 4>&         signUpLine,
                               std::array<SChar, MAX_CU_SIZE + 4>&         signDownLine)
{
  for (Int typeIdx = 0; typeIdx < NUM_SAO_NEW_TYPES; ++typeIdx)
  {
    SaoStatData& statsData = outStats[typeIdx];
    statsData.reset();

    const Pel* srcLine = srcLine0;
    const Pel* orgLine = orgLine0;
    const Int  sR      = deferRight ? skipLinesR[typeIdx] : 1;
    const Int  sB      = deferBelow ? skipLinesB[typeIdx] : 1;

    switch (typeIdx)
    {
    case SAO_TYPE_EO_0:
    {
      Int64*    diff   = statsData.diff.data() + 2;
      Int64*    count  = statsData.count.data() + 2;
      const Int startX = avail.left ? 0 : 1;
      const Int endX   = deferRight ? (width - sR) : (avail.right ? width : (width - 1));
      const Int endY   = deferBelow ? (height - sB) : height;
      for (Int y = 0; y < endY; ++y)
      {
        SChar signLeft = static_cast<SChar>(saoStatSgn(srcLine[startX] - srcLine[startX - 1]));
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signRight = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLine[x + 1]));
          const Int   edgeType  = signRight + signLeft;
          signLeft              = static_cast<SChar>(-signRight);
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }
      break;
    }
    case SAO_TYPE_EO_90:
    {
      Int64*    diff   = statsData.diff.data() + 2;
      Int64*    count  = statsData.count.data() + 2;
      const Int startX = 0;
      const Int endX   = deferRight ? (width - sR) : width;
      const Int startY = avail.above ? 0 : 1;
      const Int endY   = deferBelow ? (height - sB) : (avail.below ? height : (height - 1));
      if (!avail.above)
      {
        srcLine += srcStride;
        orgLine += orgStride;
      }
      const Pel* srcAbove = srcLine - srcStride;
      for (Int x = startX; x < endX; ++x)
      {
        signUpLine[static_cast<size_t>(x)] = static_cast<SChar>(saoStatSgn(srcLine[x] - srcAbove[x]));
      }
      for (Int y = startY; y < endY; ++y)
      {
        const Pel* srcBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcBelow[x]));
          const Int   edgeType = signDown + signUpLine[static_cast<size_t>(x)];
          signUpLine[static_cast<size_t>(x)] = static_cast<SChar>(-signDown);
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }
      break;
    }
    case SAO_TYPE_EO_135:
    {
      Int64*    diff   = statsData.diff.data() + 2;
      Int64*    count  = statsData.count.data() + 2;
      const Int startX = avail.left ? 0 : 1;
      const Int endX   = deferRight ? (width - sR) : (avail.right ? width : (width - 1));
      const Int endY   = deferBelow ? (height - sB) : (avail.below ? height : (height - 1));

      const Pel* srcBelow = srcLine + srcStride;
      for (Int x = startX; x < endX + 1; ++x)
      {
        signUpLine[static_cast<size_t>(x)] = static_cast<SChar>(saoStatSgn(srcBelow[x] - srcLine[x - 1]));
      }
      const Pel* srcAbove        = srcLine - srcStride;
      const Int  firstLineStartX = avail.aboveLeft ? 0 : 1;
      const Int  firstLineEndX   = avail.above ? endX : 1;
      for (Int x = firstLineStartX; x < firstLineEndX; ++x)
      {
        const Int edgeType = saoStatSgn(srcLine[x] - srcAbove[x - 1]) - signUpLine[static_cast<size_t>(x + 1)];
        diff[edgeType] += (orgLine[x] - srcLine[x]);
        count[edgeType]++;
      }
      srcLine += srcStride;
      orgLine += orgStride;
      for (Int y = 1; y < endY; ++y)
      {
        srcBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcBelow[x + 1]));
          const Int   edgeType = signDown + signUpLine[static_cast<size_t>(x)];
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
          signDownLine[static_cast<size_t>(x + 1)] = static_cast<SChar>(-signDown);
        }
        signDownLine[static_cast<size_t>(startX)] =
          static_cast<SChar>(saoStatSgn(srcBelow[startX] - srcLine[startX - 1]));
        std::swap(signUpLine, signDownLine);
        srcLine += srcStride;
        orgLine += orgStride;
      }
      break;
    }
    case SAO_TYPE_EO_45:
    {
      Int64*     diff   = statsData.diff.data() + 2;
      Int64*     count  = statsData.count.data() + 2;
      SChar*     upPtr  = signUpLine.data() + 1;
      const Int  startX = avail.left ? 0 : 1;
      const Int  endX   = deferRight ? (width - sR) : (avail.right ? width : (width - 1));
      const Int  endY   = deferBelow ? (height - sB) : (avail.below ? height : (height - 1));

      const Pel* srcBelow = srcLine + srcStride;
      for (Int x = startX - 1; x < endX; ++x)
      {
        upPtr[x] = static_cast<SChar>(saoStatSgn(srcBelow[x] - srcLine[x + 1]));
      }
      const Pel* srcAbove        = srcLine - srcStride;
      const Int  firstLineStartX = avail.above ? startX : endX;
      const Int  firstLineEndX   = (!deferRight && avail.aboveRight) ? width : endX;
      for (Int x = firstLineStartX; x < firstLineEndX; ++x)
      {
        const Int edgeType = saoStatSgn(srcLine[x] - srcAbove[x + 1]) - upPtr[x - 1];
        diff[edgeType] += (orgLine[x] - srcLine[x]);
        count[edgeType]++;
      }
      srcLine += srcStride;
      orgLine += orgStride;
      for (Int y = 1; y < endY; ++y)
      {
        srcBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcBelow[x - 1]));
          const Int   edgeType = signDown + upPtr[x];
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
          upPtr[x - 1] = static_cast<SChar>(-signDown);
        }
        upPtr[endX - 1] = static_cast<SChar>(saoStatSgn(srcBelow[endX - 1] - srcLine[endX]));
        srcLine += srcStride;
        orgLine += orgStride;
      }
      break;
    }
    case SAO_TYPE_BO:
    {
      Int64*    diff      = statsData.diff.data();
      Int64*    count     = statsData.count.data();
      const Int endX      = deferRight ? (width - sR) : width;
      const Int endY      = deferBelow ? (height - sB) : height;
      const Int shiftBits = channelBitDepth - NUM_SAO_BO_CLASSES_LOG2;
      for (Int y = 0; y < endY; ++y)
      {
        for (Int x = 0; x < endX; ++x)
        {
          const Int bandIdx = srcLine[x] >> shiftBits;
          diff[bandIdx] += (orgLine[x] - srcLine[x]);
          count[bandIdx]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }
      break;
    }
    default:
      assert(false && "Unsupported SAO type");
      break;
    }
    (void)compIdx;
  }
}

void accumulatePreDbfStripCtu(Int                                         channelBitDepth,
                              Int                                         width,
                              Int                                         height,
                              const Pel*                                  preLine0,
                              ptrdiff_t                                   preStride,
                              const Pel*                                  orgLine0,
                              ptrdiff_t                                   orgStride,
                              const SaoBoundaryAvail&                     avail,
                              bool                                        deferRight,
                              bool                                        deferBelow,
                              const Int                                   skipLinesR[NUM_SAO_NEW_TYPES],
                              const Int                                   skipLinesB[NUM_SAO_NEW_TYPES],
                              std::array<SaoStatData, NUM_SAO_NEW_TYPES>& outStats)
{
  const Int shiftBits = channelBitDepth - NUM_SAO_BO_CLASSES_LOG2;
  for (Int typeIdx = 0; typeIdx < NUM_SAO_NEW_TYPES; ++typeIdx)
  {
    const Int sR        = deferRight ? skipLinesR[typeIdx] : 0;
    const Int sB        = deferBelow ? skipLinesB[typeIdx] : 0;
    const Int coreEndX  = width - sR;
    const Int coreEndY  = height - sB;
    SaoStatData& stats  = outStats[typeIdx];
    Int64*       eoDiff = stats.diff.data() + 2;
    Int64*       eoCnt  = stats.count.data() + 2;

    for (Int y = 0; y < height; ++y)
    {
      const bool inRightStrip  = deferRight && (y < coreEndY);
      const bool inBottomStrip = deferBelow && (y >= coreEndY);
      if (!inRightStrip && !inBottomStrip)
      {
        continue;
      }
      const Int xBegin = inBottomStrip ? 0 : coreEndX;
      const Pel* pCur  = preLine0 + static_cast<ptrdiff_t>(y) * preStride;
      const Pel* pOrg  = orgLine0 + static_cast<ptrdiff_t>(y) * orgStride;

      for (Int x = xBegin; x < width; ++x)
      {
        switch (typeIdx)
        {
        case SAO_TYPE_EO_0:
          if ((x > 0 || avail.left) && (x + 1 < width))
          {
            const Int et = saoStatSgn(pCur[x] - pCur[x - 1]) + saoStatSgn(pCur[x] - pCur[x + 1]);
            eoDiff[et] += (pOrg[x] - pCur[x]);
            eoCnt[et]++;
          }
          break;
        case SAO_TYPE_EO_90:
          if ((y > 0 || avail.above) && (y + 1 < height))
          {
            const Pel* pAbv = pCur - preStride;
            const Pel* pBlw = pCur + preStride;
            const Int  et   = saoStatSgn(pCur[x] - pAbv[x]) + saoStatSgn(pCur[x] - pBlw[x]);
            eoDiff[et] += (pOrg[x] - pCur[x]);
            eoCnt[et]++;
          }
          break;
        case SAO_TYPE_EO_135:
          if (((x > 0 && y > 0) || (x > 0 && avail.above) || (y > 0 && avail.left) || (x == 0 && y == 0 && avail.aboveLeft)) &&
              (x + 1 < width) && (y + 1 < height))
          {
            const Pel* pAbv = pCur - preStride;
            const Pel* pBlw = pCur + preStride;
            const Int  et   = saoStatSgn(pCur[x] - pAbv[x - 1]) + saoStatSgn(pCur[x] - pBlw[x + 1]);
            eoDiff[et] += (pOrg[x] - pCur[x]);
            eoCnt[et]++;
          }
          break;
        case SAO_TYPE_EO_45:
          if ((x > 0 || avail.left) && (y > 0 || avail.above) && (x + 1 < width) && (y + 1 < height))
          {
            const Pel* pAbv = pCur - preStride;
            const Pel* pBlw = pCur + preStride;
            const Int  et   = saoStatSgn(pCur[x] - pAbv[x + 1]) + saoStatSgn(pCur[x] - pBlw[x - 1]);
            eoDiff[et] += (pOrg[x] - pCur[x]);
            eoCnt[et]++;
          }
          break;
        case SAO_TYPE_BO:
        {
          const Int bandIdx = pCur[x] >> shiftBits;
          stats.diff[bandIdx] += (pOrg[x] - pCur[x]);
          stats.count[bandIdx]++;
          break;
        }
        default:
          break;
        }
      }
    }
  }
}

void deriveOffsetsStaticFixedPoint(Int                channelBitDepth,
                                   Int                typeIdc,
                                   int64_t            lambdaQ16,
                                   const SaoStatData& statData,
                                   Int*               quantOffsets,
                                   Int&               typeAuxInfo)
{
  const Int offsetTh   = SampleAdaptiveOffset::getMaxOffsetQVal(channelBitDepth);
  const Int stepLog2   = saoOffsetStepLog2(channelBitDepth);
  std::memset(quantOffsets, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);

  const Int numClasses = (typeIdc == SAO_TYPE_BO) ? static_cast<Int>(NUM_SAO_BO_CLASSES)
                                                  : static_cast<Int>(NUM_SAO_EO_CLASSES);
  for (Int classIdx = 0; classIdx < numClasses; ++classIdx)
  {
    if ((typeIdc != SAO_TYPE_BO) && (classIdx == SAO_CLASS_EO_PLAIN))
    {
      continue;
    }
    if (statData.count[classIdx] == 0)
    {
      continue;
    }

    const Int64 num        = statData.diff[classIdx] * (Int64(1) << (channelBitDepth - 8));
    const Int64 den        = statData.count[classIdx] << stepLog2;
    quantOffsets[classIdx] = Clip3(-offsetTh, offsetTh, roundDivInt64(num, den));
  }

  auto iterOffset = [&](Int offsetInput, Int64 count, Int64 diffSum, Int64& bestDist, int64_t& bestCostQ16) -> Int
  {
    Int     iter     = offsetInput;
    Int     outOff   = 0;
    int64_t minCost  = lambdaQ16;
    while (iter != 0)
    {
      Int64 rate = (typeIdc == SAO_TYPE_BO) ? (std::abs(iter) + 2) : (std::abs(iter) + 1);
      if (std::abs(iter) == offsetTh)
      {
        --rate;
      }
      const Int     tempOff  = iter * (1 << stepLog2);
      const Int64   tempDist = count * tempOff * tempOff - diffSum * tempOff * 2;
      const int64_t tempCost = static_cast<int64_t>(tempDist) * 65536 + lambdaQ16 * static_cast<int64_t>(rate);
      if (tempCost < minCost)
      {
        minCost   = tempCost;
        outOff    = iter;
        bestDist  = tempDist;
        bestCostQ16 = tempCost;
      }
      iter = (iter > 0) ? (iter - 1) : (iter + 1);
    }
    return outOff;
  };

  switch (typeIdc)
  {
  case SAO_TYPE_EO_0:
  case SAO_TYPE_EO_90:
  case SAO_TYPE_EO_135:
  case SAO_TYPE_EO_45:
  {
    Int64   classDist = 0;
    int64_t classCost = 0;
    for (Int classIdx = 0; classIdx < NUM_SAO_EO_CLASSES; ++classIdx)
    {
      if ((classIdx == SAO_CLASS_EO_FULL_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_PEAK && quantOffsets[classIdx] > 0) ||
          (classIdx == SAO_CLASS_EO_FULL_PEAK && quantOffsets[classIdx] > 0))
      {
        quantOffsets[classIdx] = 0;
      }
      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = iterOffset(quantOffsets[classIdx], statData.count[classIdx], statData.diff[classIdx],
                                            classDist, classCost);
      }
    }
    typeAuxInfo = 0;
    break;
  }
  case SAO_TYPE_BO:
  {
    Int64   distBO[NUM_SAO_BO_CLASSES]{};
    int64_t costBO[NUM_SAO_BO_CLASSES]{};
    for (Int classIdx = 0; classIdx < NUM_SAO_BO_CLASSES; ++classIdx)
    {
      costBO[classIdx] = lambdaQ16;
      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = iterOffset(quantOffsets[classIdx], statData.count[classIdx], statData.diff[classIdx],
                                            distBO[classIdx], costBO[classIdx]);
      }
    }
    int64_t minCost = kMaxSaoFixedPointCost;
    for (Int band = 0; band < NUM_SAO_BO_CLASSES - 4 + 1; ++band)
    {
      const int64_t cost = costBO[band] + costBO[band + 1] + costBO[band + 2] + costBO[band + 3];
      if (cost < minCost)
      {
        minCost     = cost;
        typeAuxInfo = band;
      }
    }
    Int clearQuantOffset[NUM_SAO_BO_CLASSES]{};
    for (Int i = 0; i < 4; ++i)
    {
      const Int band         = (typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
      clearQuantOffset[band] = quantOffsets[band];
    }
    std::memcpy(quantOffsets, clearQuantOffset, sizeof(Int) * NUM_SAO_BO_CLASSES);
    break;
  }
  default:
    assert(false && "Unsupported SAO type");
    break;
  }
}

void deriveModeNewStaticFixedPoint(ChromaFormat                      chromaFmt,
                                   const BitDepths&                  bitDepths,
                                   SAOBlkParam*                      mergeList[NUM_SAO_MERGE_TYPES],
                                   const Bool*                       sliceEnabled,
                                   const EncSampleAdaptiveOffset::CtuSaoStats& ctuStats,
                                   const StaticRateTable&            rateTable,
                                   int64_t                           lambdaYQ16,
                                   int64_t                           lambdaCQ16,
                                   uint32_t                          chromaWeightQ12,
                                   SAOBlkParam&                      modeParam,
                                   int64_t&                          modeNormCostQ16)
{
  const UInt numberOfComponents = getNumberValidComponents(chromaFmt);
  const bool leftAvail          = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail         = (mergeList[SAO_MERGE_ABOVE] != nullptr);

  Int64     dist[MAX_NUM_COMPONENT]{};
  Int64     modeDist[MAX_NUM_COMPONENT]{};
  SAOOffset testOffset[MAX_NUM_COMPONENT];
  Int       invQuantOffset[MAX_NUM_SAO_CLASSES]{};

  modeParam[COMPONENT_Y].modeIdc = SAO_MODE_OFF;

  {
    const ComponentID compIdx  = COMPONENT_Y;
    const Int         bitDepth = bitDepths.recon[CHANNEL_TYPE_LUMA];
    modeParam[compIdx].modeIdc = SAO_MODE_OFF;
    modeDist[compIdx]          = 0;
    const uint32_t offFracBits =
      StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, compIdx, modeParam[compIdx], sliceEnabled[compIdx] != 0, bitDepth);
    int64_t minCostQ16 = saoFracBitsCostQ16(offFracBits, lambdaYQ16);

    if (sliceEnabled[compIdx] != 0)
    {
      for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
      {
        testOffset[compIdx].modeIdc = SAO_MODE_NEW;
        testOffset[compIdx].typeIdc = typeIdc;

        deriveOffsetsStaticFixedPoint(bitDepth, typeIdc, lambdaYQ16, ctuStats[compIdx][typeIdc],
                                      testOffset[compIdx].offset, testOffset[compIdx].typeAuxInfo);
        invertQuantOffsetsStatic(bitDepth, typeIdc, testOffset[compIdx].typeAuxInfo,
                                 invQuantOffset, testOffset[compIdx].offset);
        dist[compIdx] = getSaoDistortionStatic(typeIdc, testOffset[compIdx].typeAuxInfo,
                                               invQuantOffset, ctuStats[compIdx][typeIdc]);

        const uint32_t rateQ15 =
          StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, compIdx, testOffset[compIdx], sliceEnabled[compIdx] != 0, bitDepth);
        const int64_t costQ16 = static_cast<int64_t>(dist[compIdx]) * 65536 + saoFracBitsCostQ16(rateQ15, lambdaYQ16);
        if (costQ16 < minCostQ16)
        {
          minCostQ16         = costQ16;
          modeDist[compIdx]  = dist[compIdx];
          modeParam[compIdx] = testOffset[compIdx];
        }
      }
    }
  }

  {
    const Int chromaBitDepth = bitDepths.recon[CHANNEL_TYPE_CHROMA];
    int64_t   costQ16        = 0;
    for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
    {
      const ComponentID component  = ComponentID(componentIndex);
      modeParam[component].modeIdc = SAO_MODE_OFF;
      modeDist[component]          = 0;
      const uint32_t fracBits =
        StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, component, modeParam[component],
                                                       sliceEnabled[component] != 0, chromaBitDepth);
      costQ16 += saoFracBitsCostQ16(fracBits, lambdaCQ16);
    }

    int64_t minCostQ16 = costQ16;
    for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
    {
      costQ16 = 0;
      for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
      {
        const ComponentID component = ComponentID(componentIndex);
        if (sliceEnabled[component] == 0)
        {
          testOffset[component].modeIdc = SAO_MODE_OFF;
          dist[component]               = 0;
          continue;
        }
        testOffset[component].modeIdc = SAO_MODE_NEW;
        testOffset[component].typeIdc = typeIdc;

        deriveOffsetsStaticFixedPoint(chromaBitDepth, typeIdc, lambdaCQ16, ctuStats[component][typeIdc],
                                      testOffset[component].offset, testOffset[component].typeAuxInfo);
        invertQuantOffsetsStatic(chromaBitDepth, typeIdc, testOffset[component].typeAuxInfo,
                                 invQuantOffset, testOffset[component].offset);
        dist[component] = getSaoDistortionStatic(typeIdc, testOffset[component].typeAuxInfo,
                                                 invQuantOffset, ctuStats[component][typeIdc]);

        const uint32_t fracBits =
          StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, component, testOffset[component],
                                                         sliceEnabled[component] != 0, chromaBitDepth);
        costQ16 += static_cast<int64_t>(dist[component]) * 65536 + saoFracBitsCostQ16(fracBits, lambdaCQ16);
      }

      if (costQ16 < minCostQ16)
      {
        minCostQ16 = costQ16;
        for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
        {
          modeDist[componentIndex]  = dist[componentIndex];
          modeParam[componentIndex] = testOffset[componentIndex];
        }
      }
    }
  }

  const int64_t  chromaDistSum = static_cast<int64_t>(modeDist[COMPONENT_Cb] + modeDist[COMPONENT_Cr]);
  const int64_t  normDistQ16   = static_cast<int64_t>(modeDist[COMPONENT_Y]) * 65536 +
                                 chromaDistSum * static_cast<int64_t>(chromaWeightQ12) * 16;
  const uint32_t blkFracBits =
    StaticRateEstimator::estimateSaoBlkParamFracBits(rateTable, modeParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
  modeNormCostQ16 = normDistQ16 + saoFracBitsCostQ16(blkFracBits, lambdaYQ16);
}

void deriveModeMergeStaticFixedPoint(ChromaFormat                      chromaFmt,
                                     const BitDepths&                  bitDepths,
                                     SAOBlkParam*                      mergeList[NUM_SAO_MERGE_TYPES],
                                     const Bool*                       sliceEnabled,
                                     const EncSampleAdaptiveOffset::CtuSaoStats& ctuStats,
                                     const StaticRateTable&            rateTable,
                                     int64_t                           lambdaYQ16,
                                     uint32_t                          chromaWeightQ12,
                                     SAOBlkParam&                      modeParam,
                                     int64_t&                          modeNormCostQ16)
{
  modeNormCostQ16              = kMaxSaoFixedPointCost;
  const Int  numberOfComponents = static_cast<Int>(getNumberValidComponents(chromaFmt));
  const bool leftAvail          = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail         = (mergeList[SAO_MERGE_ABOVE] != nullptr);
  SAOBlkParam testBlkParam;

  for (Int mergeType = 0; mergeType < NUM_SAO_MERGE_TYPES; ++mergeType)
  {
    if (mergeList[mergeType] == nullptr)
    {
      continue;
    }

    testBlkParam        = *mergeList[mergeType];
    int64_t normDistQ16 = 0;
    for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
    {
      testBlkParam[compIdx].modeIdc = SAO_MODE_MERGE;
      testBlkParam[compIdx].typeIdc = mergeType;

      const SAOOffset& mergedOffsetParam = (*mergeList[mergeType])[compIdx];
      if (mergedOffsetParam.modeIdc != SAO_MODE_OFF)
      {
        const Int64 d = getSaoDistortionStatic(mergedOffsetParam.typeIdc,
                                               mergedOffsetParam.typeAuxInfo,
                                               mergedOffsetParam.offset,
                                               ctuStats[compIdx][mergedOffsetParam.typeIdc]);
        if (compIdx == COMPONENT_Y)
        {
          normDistQ16 += static_cast<int64_t>(d) * 65536;
        }
        else
        {
          normDistQ16 += static_cast<int64_t>(d) * static_cast<int64_t>(chromaWeightQ12) * 16;
        }
      }
    }

    const uint32_t fracBits = StaticRateEstimator::estimateSaoBlkParamFracBits(
      rateTable, testBlkParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
    const int64_t costQ16 = normDistQ16 + saoFracBitsCostQ16(fracBits, lambdaYQ16);

    if (costQ16 < modeNormCostQ16)
    {
      modeNormCostQ16 = costQ16;
      modeParam       = testBlkParam;
    }
  }
}

} // namespace

void SaoStatData::reset()
{
  diff.fill(0);
  count.fill(0);
}

SaoStatData& SaoStatData::operator+=(const SaoStatData& src)
{
  for (UInt i = 0; i < MAX_NUM_SAO_CLASSES; ++i)
  {
    diff[i] += src.diff[i];
    count[i] += src.count[i];
  }
  return *this;
}

void EncSampleAdaptiveOffset::createEncData(bool isPreDBFSamplesUsed)
{
  m_goOnState.init(nullptr);
  for (BitEstimator& state : m_rdStates)
  {
    state.init(nullptr);
  }

  m_statData.assign(static_cast<size_t>(m_numCTUsPic), CtuSaoStats{});
  m_reconParams.assign(static_cast<size_t>(m_numCTUsPic), SAOBlkParam{});
  if (isPreDBFSamplesUsed)
  {
    m_preDBFstatData.assign(static_cast<size_t>(m_numCTUsPic), CtuSaoStats{});
  }
  else
  {
    m_preDBFstatData.clear();
  }

  std::memset(m_saoDisabledRate, 0, sizeof(m_saoDisabledRate));

  for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
  {
    m_skipLinesR[COMPONENT_Y][typeIdc] = 5;
    m_skipLinesR[COMPONENT_Cb][typeIdc] = m_skipLinesR[COMPONENT_Cr][typeIdc] = 3;

    m_skipLinesB[COMPONENT_Y][typeIdc] = 4;
    m_skipLinesB[COMPONENT_Cb][typeIdc] = m_skipLinesB[COMPONENT_Cr][typeIdc] = 2;

    if (isPreDBFSamplesUsed)
    {
      switch (typeIdc)
      {
      case SAO_TYPE_EO_0:
        m_skipLinesR[COMPONENT_Y][typeIdc]  = 5;
        m_skipLinesR[COMPONENT_Cb][typeIdc] = m_skipLinesR[COMPONENT_Cr][typeIdc] = 3;
        m_skipLinesB[COMPONENT_Y][typeIdc]  = 3;
        m_skipLinesB[COMPONENT_Cb][typeIdc] = m_skipLinesB[COMPONENT_Cr][typeIdc] = 1;
        break;
      case SAO_TYPE_EO_90:
        m_skipLinesR[COMPONENT_Y][typeIdc]  = 4;
        m_skipLinesR[COMPONENT_Cb][typeIdc] = m_skipLinesR[COMPONENT_Cr][typeIdc] = 2;
        m_skipLinesB[COMPONENT_Y][typeIdc]  = 4;
        m_skipLinesB[COMPONENT_Cb][typeIdc] = m_skipLinesB[COMPONENT_Cr][typeIdc] = 2;
        break;
      case SAO_TYPE_EO_135:
      case SAO_TYPE_EO_45:
        m_skipLinesR[COMPONENT_Y][typeIdc]  = 5;
        m_skipLinesR[COMPONENT_Cb][typeIdc] = m_skipLinesR[COMPONENT_Cr][typeIdc] = 3;
        m_skipLinesB[COMPONENT_Y][typeIdc]  = 4;
        m_skipLinesB[COMPONENT_Cb][typeIdc] = m_skipLinesB[COMPONENT_Cr][typeIdc] = 2;
        break;
      case SAO_TYPE_BO:
        m_skipLinesR[COMPONENT_Y][typeIdc]  = 4;
        m_skipLinesR[COMPONENT_Cb][typeIdc] = m_skipLinesR[COMPONENT_Cr][typeIdc] = 2;
        m_skipLinesB[COMPONENT_Y][typeIdc]  = 3;
        m_skipLinesB[COMPONENT_Cb][typeIdc] = m_skipLinesB[COMPONENT_Cr][typeIdc] = 1;
        break;
      default:
        assert(false && "Unsupported SAO type");
        break;
      }
    }
  }
}

void EncSampleAdaptiveOffset::destroyEncData()
{
  m_statData.clear();
  m_preDBFstatData.clear();
  m_reconParams.clear();
}

void EncSampleAdaptiveOffset::initRDOCabacCoder(const Slice& slice)
{
  m_goOnState.init(nullptr);
  for (BitEstimator& state : m_rdStates)
  {
    state.init(nullptr);
  }
  CABACWriter(m_goOnState).initCtxModels(slice);
  m_goOnState.setBinCountingEnableFlag(true);
  m_goOnState.setBinsCoded(0);
  m_goOnState.resetBits();
  m_goOnState.store(m_rdStates[SAO_CABAC_PIC_INIT]);
}

void EncSampleAdaptiveOffset::getPreDBFStatistics(const Picture& pic)
{
  getStatistics(m_preDBFstatData, pic, false, true);
}

void EncSampleAdaptiveOffset::addPreDBFStatistics(std::vector<CtuSaoStats>& blkStats) const
{
  for (Int n = 0; n < m_numCTUsPic; ++n)
  {
    for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
    {
      for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
      {
        blkStats[static_cast<size_t>(n)][compIdx][typeIdc] +=
          m_preDBFstatData[static_cast<size_t>(n)][compIdx][typeIdc];
      }
    }
  }
}

void EncSampleAdaptiveOffset::processPicture(Picture&      pic,
                                             Bool          sliceEnabled[MAX_NUM_COMPONENT],
                                             const Double* lambdas,
                                             bool          testSAODisableAtPictureLevel,
                                             Double        saoEncodingRate,
                                             Double        saoEncodingRateChroma,
                                             bool          isPreDBFSamplesUsed)
{
  std::memcpy(m_lambda, lambdas, sizeof(m_lambda));

  const UInt numComps = getNumberValidComponents(m_chromaFormatIDC);
  for (UInt compIdx = 0; compIdx < numComps; ++compIdx)
  {
    m_tempPlanes[compIdx].copyAndExtendBorder(pic.recBuf(ComponentID(compIdx)));
  }

  getStatistics(m_statData, pic, true, false);
  if (isPreDBFSamplesUsed)
  {
    addPreDBFStatistics(m_statData);
  }

  decidePicParams(sliceEnabled, pic.slice(0).depth, saoEncodingRate, saoEncodingRateChroma);
  std::vector<SAOBlkParam> reconParams(static_cast<size_t>(m_numCTUsPic));
  decideBlkParams(pic,
                  sliceEnabled,
                  m_statData,
                  reconParams.data(),
                  pic.saoBlkParams.data(),
                  testSAODisableAtPictureLevel,
                  saoEncodingRate,
                  saoEncodingRateChroma);
}

void EncSampleAdaptiveOffset::getStatistics(std::vector<CtuSaoStats>& blkStats,
                                            const Picture&            pic,
                                            bool                      useTempPlanes,
                                            bool                      isCalculatePreDeblockSamples)
{
  const Int        numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  const BitDepths& bitDepths          = pic.slice(0).sps.bitDepths;

  for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
  {
    const Int yPos   = (ctuRsAddr / m_numCTUInWidth) * m_maxCUHeight;
    const Int xPos   = (ctuRsAddr % m_numCTUInWidth) * m_maxCUWidth;
    const Int height = (yPos + m_maxCUHeight > m_picHeight) ? (m_picHeight - yPos) : m_maxCUHeight;
    const Int width  = (xPos + m_maxCUWidth > m_picWidth) ? (m_picWidth - xPos) : m_maxCUWidth;

    SaoBoundaryAvail avail = pic.deriveLoopFilterBoundaryAvail(ctuRsAddr);
    avail.right            = (xPos + m_maxCUWidth < m_picWidth);
    avail.below            = (yPos + m_maxCUHeight < m_picHeight);
    avail.belowRight       = (avail.right && avail.below);
    avail.belowLeft        = ((xPos > 0) && avail.below);
    avail.aboveRight       = ((yPos > 0) && avail.right);

    for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
    {
      const ComponentID component = ComponentID(compIdx);
      const UInt        csx       = getComponentScaleX(component, pic.chromaFormat);
      const UInt        csy       = getComponentScaleY(component, pic.chromaFormat);
      const Area        compArea(static_cast<uint32_t>(xPos) >> csx,
                                 static_cast<uint32_t>(yPos) >> csy,
                                 static_cast<uint32_t>(width) >> csx,
                                 static_cast<uint32_t>(height) >> csy);
      const CPelBuf     orgBlk = pic.orgBuf(component).subBuf(compArea);
      const CPelBuf     srcBlk = (useTempPlanes ? m_tempPlanes[compIdx].view() : pic.recBuf(component)).subBuf(compArea);

      getBlkStats(component,
                  bitDepths.recon[toChannelType(component)],
                  blkStats[static_cast<size_t>(ctuRsAddr)][component].data(),
                  srcBlk,
                  orgBlk,
                  avail,
                  isCalculatePreDeblockSamples);
    }
  }
}

void EncSampleAdaptiveOffset::decidePicParams(Bool*  sliceEnabled,
                                              Int    picTempLayer,
                                              Double saoEncodingRate,
                                              Double saoEncodingRateChroma) const
{
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));

  for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
  {
    sliceEnabled[compIdx] = false;
  }

  for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
  {
    sliceEnabled[compIdx] = true;

    if (saoEncodingRate > 0.0)
    {
      if (saoEncodingRateChroma > 0.0)
      {
        if ((picTempLayer > 0) &&
            (m_saoDisabledRate[compIdx][picTempLayer - 1] >
             ((compIdx == COMPONENT_Y) ? saoEncodingRate : saoEncodingRateChroma)))
        {
          sliceEnabled[compIdx] = false;
        }
      }
      else
      {
        if ((picTempLayer > 0) && (m_saoDisabledRate[COMPONENT_Y][0] > saoEncodingRate))
        {
          sliceEnabled[compIdx] = false;
        }
      }
    }
  }
}

Int64 EncSampleAdaptiveOffset::estSaoDist(Int64 count, Int64 offset, Int64 diffSum, Int shift)
{
  return (count * offset * offset - diffSum * offset * 2) >> shift;
}

Int EncSampleAdaptiveOffset::estIterOffset(Int     typeIdx,
                                           Double  lambda,
                                           Int     offsetInput,
                                           Int64   count,
                                           Int64   diffSum,
                                           Int     shift,
                                           Int     bitIncrease,
                                           Int64&  bestDist,
                                           Double& bestCost,
                                           Int     offsetTh)
{
  Int    iterOffset   = offsetInput;
  Int    offsetOutput = 0;
  Double tempMinCost  = lambda;

  while (iterOffset != 0)
  {
    Int64 tempRate = (typeIdx == SAO_TYPE_BO) ? (std::abs(iterOffset) + 2) : (std::abs(iterOffset) + 1);
    if (std::abs(iterOffset) == offsetTh)
    {
      --tempRate;
    }

    const Int    tempOffset = iterOffset * (1 << bitIncrease);
    const Int64  tempDist   = estSaoDist(count, tempOffset, diffSum, shift);
    const Double tempCost   = static_cast<Double>(tempDist) + lambda * static_cast<Double>(tempRate);
    if (tempCost < tempMinCost)
    {
      tempMinCost  = tempCost;
      offsetOutput = iterOffset;
      bestDist     = tempDist;
      bestCost     = tempCost;
    }
    iterOffset = (iterOffset > 0) ? (iterOffset - 1) : (iterOffset + 1);
  }
  return offsetOutput;
}

Int64 EncSampleAdaptiveOffset::getDistortion(Int                /*channelBitDepth*/,
                                             Int                typeIdc,
                                             Int                typeAuxInfo,
                                             const Int*         invQuantOffset,
                                             const SaoStatData& statData) const
{
  Int64     dist  = 0;
  const Int shift = 0;

  switch (typeIdc)
  {
  case SAO_TYPE_EO_0:
  case SAO_TYPE_EO_90:
  case SAO_TYPE_EO_135:
  case SAO_TYPE_EO_45:
    for (Int offsetIdx = 0; offsetIdx < NUM_SAO_EO_CLASSES; ++offsetIdx)
    {
      dist += estSaoDist(statData.count[offsetIdx], invQuantOffset[offsetIdx], statData.diff[offsetIdx], shift);
    }
    break;
  case SAO_TYPE_BO:
    for (Int offsetIdx = typeAuxInfo; offsetIdx < typeAuxInfo + 4; ++offsetIdx)
    {
      const Int bandIdx = offsetIdx % NUM_SAO_BO_CLASSES;
      dist += estSaoDist(statData.count[bandIdx], invQuantOffset[bandIdx], statData.diff[bandIdx], shift);
    }
    break;
  default:
    assert(false && "Unsupported SAO type");
    break;
  }

  return dist;
}

void EncSampleAdaptiveOffset::deriveOffsets(ComponentID        compIdx,
                                            Int                channelBitDepth,
                                            Int                typeIdc,
                                            const SaoStatData& statData,
                                            Int*               quantOffsets,
                                            Int&               typeAuxInfo) const
{
  const Int bitDepth = channelBitDepth;
  const Int shift    = 0;
  const Int offsetTh = getMaxOffsetQVal(channelBitDepth);

  std::memset(quantOffsets, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);

  const Int numClasses = (typeIdc == SAO_TYPE_BO) ? static_cast<Int>(NUM_SAO_BO_CLASSES)
                                                  : static_cast<Int>(NUM_SAO_EO_CLASSES);
  for (Int classIdx = 0; classIdx < numClasses; ++classIdx)
  {
    if ((typeIdc != SAO_TYPE_BO) && (classIdx == SAO_CLASS_EO_PLAIN))
    {
      continue;
    }
    if (statData.count[classIdx] == 0)
    {
      continue;
    }

    quantOffsets[classIdx] = static_cast<Int>(xRoundIbdi(
      bitDepth,
      static_cast<Double>(statData.diff[classIdx] * (Int64(1) << (bitDepth - 8))) /
        static_cast<Double>(statData.count[classIdx] << m_offsetStepLog2[compIdx])));
    quantOffsets[classIdx] = Clip3(-offsetTh, offsetTh, quantOffsets[classIdx]);
  }

  switch (typeIdc)
  {
  case SAO_TYPE_EO_0:
  case SAO_TYPE_EO_90:
  case SAO_TYPE_EO_135:
  case SAO_TYPE_EO_45:
  {
    Int64  classDist = 0;
    Double classCost = 0.0;
    for (Int classIdx = 0; classIdx < NUM_SAO_EO_CLASSES; ++classIdx)
    {
      if ((classIdx == SAO_CLASS_EO_FULL_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_PEAK && quantOffsets[classIdx] > 0) ||
          (classIdx == SAO_CLASS_EO_FULL_PEAK && quantOffsets[classIdx] > 0))
      {
        quantOffsets[classIdx] = 0;
      }

      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = estIterOffset(typeIdc,
                                               m_lambda[compIdx],
                                               quantOffsets[classIdx],
                                               statData.count[classIdx],
                                               statData.diff[classIdx],
                                               shift,
                                               static_cast<Int>(m_offsetStepLog2[compIdx]),
                                               classDist,
                                               classCost,
                                               offsetTh);
      }
    }
    typeAuxInfo = 0;
    break;
  }
  case SAO_TYPE_BO:
  {
    Int64  distBOClasses[NUM_SAO_BO_CLASSES]{};
    Double costBOClasses[NUM_SAO_BO_CLASSES]{};
    for (Int classIdx = 0; classIdx < NUM_SAO_BO_CLASSES; ++classIdx)
    {
      costBOClasses[classIdx] = m_lambda[compIdx];
      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = estIterOffset(typeIdc,
                                               m_lambda[compIdx],
                                               quantOffsets[classIdx],
                                               statData.count[classIdx],
                                               statData.diff[classIdx],
                                               shift,
                                               static_cast<Int>(m_offsetStepLog2[compIdx]),
                                               distBOClasses[classIdx],
                                               costBOClasses[classIdx],
                                               offsetTh);
      }
    }

    Double minCost = MAX_DOUBLE;
    for (Int band = 0; band < NUM_SAO_BO_CLASSES - 4 + 1; ++band)
    {
      const Double cost =
        costBOClasses[band] + costBOClasses[band + 1] + costBOClasses[band + 2] + costBOClasses[band + 3];
      if (cost < minCost)
      {
        minCost     = cost;
        typeAuxInfo = band;
      }
    }

    Int clearQuantOffset[NUM_SAO_BO_CLASSES]{};
    for (Int i = 0; i < 4; ++i)
    {
      const Int band       = (typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
      clearQuantOffset[band] = quantOffsets[band];
    }
    std::memcpy(quantOffsets, clearQuantOffset, sizeof(Int) * NUM_SAO_BO_CLASSES);
    break;
  }
  default:
    assert(false && "Unsupported SAO type");
    break;
  }
}

void EncSampleAdaptiveOffset::deriveModeNewRDO(const BitDepths&                bitDepths,
                                               Int                             ctuRsAddr,
                                               SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                                               const Bool*                     sliceEnabled,
                                               const std::vector<CtuSaoStats>& blkStats,
                                               SAOBlkParam&                    modeParam,
                                               Double&                         modeNormCost,
                                               SaoCabacStateLabel              inCabacLabel)
{
  const UInt numberOfComponents = getNumberValidComponents(m_chromaFormatIDC);
  const bool leftAvail          = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail         = (mergeList[SAO_MERGE_ABOVE] != nullptr);

  Int64     dist[MAX_NUM_COMPONENT]{};
  Int64     modeDist[MAX_NUM_COMPONENT]{};
  SAOOffset testOffset[MAX_NUM_COMPONENT];
  Int       invQuantOffset[MAX_NUM_SAO_CLASSES]{};

  modeParam[COMPONENT_Y].modeIdc = SAO_MODE_OFF;
  m_goOnState.load(m_rdStates[inCabacLabel]);
  CABACWriter(m_goOnState).codeSAOBlkParam(modeParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, true);
  m_goOnState.store(m_rdStates[SAO_CABAC_BLK_MID]);

  //------ luma --------//
  {
    const ComponentID compIdx  = COMPONENT_Y;
    const Int         bitDepth = bitDepths.recon[CHANNEL_TYPE_LUMA];
    modeParam[compIdx].modeIdc = SAO_MODE_OFF;
    m_goOnState.resetBits();
    CABACWriter(m_goOnState).codeSAOOffsetParam(compIdx, modeParam[compIdx], sliceEnabled[compIdx], bitDepth);
    modeDist[compIdx] = 0;
    Double minCost    = m_lambda[compIdx] * static_cast<Double>(m_goOnState.getNumWrittenBits());
    m_goOnState.store(m_rdStates[SAO_CABAC_BLK_TEMP]);

    if (sliceEnabled[compIdx])
    {
      for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
      {
        testOffset[compIdx].modeIdc = SAO_MODE_NEW;
        testOffset[compIdx].typeIdc = typeIdc;

        deriveOffsets(compIdx,
                      bitDepth,
                      typeIdc,
                      blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][typeIdc],
                      testOffset[compIdx].offset,
                      testOffset[compIdx].typeAuxInfo);
        invertQuantOffsets(compIdx,
                           typeIdc,
                           testOffset[compIdx].typeAuxInfo,
                           invQuantOffset,
                           testOffset[compIdx].offset);
        dist[compIdx] = getDistortion(bitDepth,
                                      testOffset[compIdx].typeIdc,
                                      testOffset[compIdx].typeAuxInfo,
                                      invQuantOffset,
                                      blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][typeIdc]);

        m_goOnState.load(m_rdStates[SAO_CABAC_BLK_MID]);
        m_goOnState.resetBits();
        CABACWriter(m_goOnState).codeSAOOffsetParam(compIdx, testOffset[compIdx], sliceEnabled[compIdx], bitDepth);
        const Int    rate = static_cast<Int>(m_goOnState.getNumWrittenBits());
        const Double cost = static_cast<Double>(dist[compIdx]) + m_lambda[compIdx] * static_cast<Double>(rate);
        if (cost < minCost)
        {
          minCost            = cost;
          modeDist[compIdx]  = dist[compIdx];
          modeParam[compIdx] = testOffset[compIdx];
          m_goOnState.store(m_rdStates[SAO_CABAC_BLK_TEMP]);
        }
      }
    }
    m_goOnState.load(m_rdStates[SAO_CABAC_BLK_TEMP]);
    m_goOnState.store(m_rdStates[SAO_CABAC_BLK_MID]);
  }

  //------ chroma --------//
  {
    const Int chromaBitDepth      = bitDepths.recon[CHANNEL_TYPE_CHROMA];
    Double    cost                = 0.0;
    UInt      previousWrittenBits = 0;
    m_goOnState.resetBits();
    for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
    {
      const ComponentID component    = ComponentID(componentIndex);
      modeParam[component].modeIdc   = SAO_MODE_OFF;
      modeDist[component]            = 0;
      CABACWriter(m_goOnState).codeSAOOffsetParam(component, modeParam[component], sliceEnabled[component], chromaBitDepth);

      const UInt currentWrittenBits = m_goOnState.getNumWrittenBits();
      cost += m_lambda[component] * static_cast<Double>(currentWrittenBits - previousWrittenBits);
      previousWrittenBits = currentWrittenBits;
    }

    Double minCost = cost;
    for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
    {
      m_goOnState.load(m_rdStates[SAO_CABAC_BLK_MID]);
      m_goOnState.resetBits();
      previousWrittenBits = 0;
      cost                = 0.0;

      for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
      {
        const ComponentID component = ComponentID(componentIndex);
        if (!sliceEnabled[component])
        {
          testOffset[component].modeIdc = SAO_MODE_OFF;
          dist[component]               = 0;
          continue;
        }
        testOffset[component].modeIdc = SAO_MODE_NEW;
        testOffset[component].typeIdc = typeIdc;

        deriveOffsets(component,
                      chromaBitDepth,
                      typeIdc,
                      blkStats[static_cast<size_t>(ctuRsAddr)][component][typeIdc],
                      testOffset[component].offset,
                      testOffset[component].typeAuxInfo);
        invertQuantOffsets(component,
                           typeIdc,
                           testOffset[component].typeAuxInfo,
                           invQuantOffset,
                           testOffset[component].offset);
        dist[component] = getDistortion(chromaBitDepth,
                                        typeIdc,
                                        testOffset[component].typeAuxInfo,
                                        invQuantOffset,
                                        blkStats[static_cast<size_t>(ctuRsAddr)][component][typeIdc]);

        CABACWriter(m_goOnState).codeSAOOffsetParam(component, testOffset[component], sliceEnabled[component], chromaBitDepth);

        const UInt currentWrittenBits = m_goOnState.getNumWrittenBits();
        cost += static_cast<Double>(dist[component]) +
                m_lambda[component] * static_cast<Double>(currentWrittenBits - previousWrittenBits);
        previousWrittenBits = currentWrittenBits;
      }

      if (cost < minCost)
      {
        minCost = cost;
        for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
        {
          modeDist[componentIndex]  = dist[componentIndex];
          modeParam[componentIndex] = testOffset[componentIndex];
        }
      }
    }
  }

  modeNormCost = 0.0;
  for (UInt componentIndex = COMPONENT_Y; componentIndex < numberOfComponents; ++componentIndex)
  {
    modeNormCost += static_cast<Double>(modeDist[componentIndex]) / m_lambda[componentIndex];
  }

  m_goOnState.load(m_rdStates[inCabacLabel]);
  m_goOnState.resetBits();
  CABACWriter(m_goOnState).codeSAOBlkParam(modeParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
  modeNormCost += static_cast<Double>(m_goOnState.getNumWrittenBits());
}

void EncSampleAdaptiveOffset::deriveModeMergeRDO(const BitDepths&                bitDepths,
                                                 Int                             ctuRsAddr,
                                                 SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                                                 const Bool*                     sliceEnabled,
                                                 const std::vector<CtuSaoStats>& blkStats,
                                                 SAOBlkParam&                    modeParam,
                                                 Double&                         modeNormCost,
                                                 SaoCabacStateLabel              inCabacLabel)
{
  modeNormCost                  = MAX_DOUBLE;
  const Int numberOfComponents  = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  const bool leftAvail          = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail         = (mergeList[SAO_MERGE_ABOVE] != nullptr);
  SAOBlkParam testBlkParam;

  for (Int mergeType = 0; mergeType < NUM_SAO_MERGE_TYPES; ++mergeType)
  {
    if (mergeList[mergeType] == nullptr)
    {
      continue;
    }

    testBlkParam    = *mergeList[mergeType];
    Double normDist = 0.0;
    for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
    {
      testBlkParam[compIdx].modeIdc = SAO_MODE_MERGE;
      testBlkParam[compIdx].typeIdc = mergeType;

      const SAOOffset& mergedOffsetParam = (*mergeList[mergeType])[compIdx];
      if (mergedOffsetParam.modeIdc != SAO_MODE_OFF)
      {
        const Int64 d = getDistortion(bitDepths.recon[toChannelType(ComponentID(compIdx))],
                                      mergedOffsetParam.typeIdc,
                                      mergedOffsetParam.typeAuxInfo,
                                      mergedOffsetParam.offset,
                                      blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][mergedOffsetParam.typeIdc]);
        normDist += static_cast<Double>(d) / m_lambda[compIdx];
      }
    }

    m_goOnState.load(m_rdStates[inCabacLabel]);
    m_goOnState.resetBits();
    CABACWriter(m_goOnState).codeSAOBlkParam(testBlkParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
    const Int    rate = static_cast<Int>(m_goOnState.getNumWrittenBits());
    const Double cost = normDist + static_cast<Double>(rate);

    if (cost < modeNormCost)
    {
      modeNormCost = cost;
      modeParam    = testBlkParam;
      m_goOnState.store(m_rdStates[SAO_CABAC_BLK_TEMP]);
    }
  }

  m_goOnState.load(m_rdStates[SAO_CABAC_BLK_TEMP]);
}

void EncSampleAdaptiveOffset::decideBlkParams(Picture&                        pic,
                                              Bool*                           sliceEnabled,
                                              const std::vector<CtuSaoStats>& blkStats,
                                              SAOBlkParam*                    reconParams,
                                              SAOBlkParam*                    codedParams,
                                              bool                            testSAODisableAtPictureLevel,
                                              Double                          saoEncodingRate,
                                              Double                          saoEncodingRateChroma)
{
  Bool      allBlksDisabled    = true;
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  for (Int compId = COMPONENT_Y; compId < numberOfComponents; ++compId)
  {
    if (sliceEnabled[compId])
    {
      allBlksDisabled = false;
    }
  }

  m_goOnState.load(m_rdStates[SAO_CABAC_PIC_INIT]);

  SAOBlkParam      modeParam;
  Double           totalCost = 0.0;
  const BitDepths& depths    = pic.slice(0).sps.bitDepths;

  for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
  {
    if (allBlksDisabled)
    {
      codedParams[ctuRsAddr].reset();
      continue;
    }

    m_goOnState.store(m_rdStates[SAO_CABAC_BLK_CUR]);

    SAOBlkParam* mergeList[NUM_SAO_MERGE_TYPES] = { nullptr };
    getMergeList(pic, ctuRsAddr, reconParams, mergeList);

    Double minCost = MAX_DOUBLE;
    for (Int mode = 0; mode < NUM_SAO_MODES; ++mode)
    {
      Double modeCost = 0.0;
      switch (mode)
      {
      case SAO_MODE_OFF:
        continue;
      case SAO_MODE_NEW:
        deriveModeNewRDO(depths, ctuRsAddr, mergeList, sliceEnabled, blkStats, modeParam, modeCost, SAO_CABAC_BLK_CUR);
        break;
      case SAO_MODE_MERGE:
        deriveModeMergeRDO(depths, ctuRsAddr, mergeList, sliceEnabled, blkStats, modeParam, modeCost, SAO_CABAC_BLK_CUR);
        break;
      default:
        assert(false && "Unsupported SAO mode");
        break;
      }

      if (modeCost < minCost)
      {
        minCost                = modeCost;
        codedParams[ctuRsAddr] = modeParam;
        m_goOnState.store(m_rdStates[SAO_CABAC_BLK_NEXT]);
      }
    }

    totalCost += minCost;
    m_goOnState.load(m_rdStates[SAO_CABAC_BLK_NEXT]);

    reconParams[ctuRsAddr] = codedParams[ctuRsAddr];
    reconstructBlkSAOParam(reconParams[ctuRsAddr], mergeList);
    offsetCTU(ctuRsAddr, m_tempPlanes, pic, reconParams[ctuRsAddr]);
  }

  if (!allBlksDisabled && (totalCost >= 0.0) && testSAODisableAtPictureLevel)
  {
    for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
    {
      codedParams[ctuRsAddr].reset();
    }
    for (UInt componentIndex = 0; componentIndex < MAX_NUM_COMPONENT; ++componentIndex)
    {
      sliceEnabled[componentIndex] = false;
    }
    m_goOnState.load(m_rdStates[SAO_CABAC_PIC_INIT]);
  }

  if (saoEncodingRate > 0.0)
  {
    const Int picTempLayer = pic.slice(0).depth;
    Int       numCtusForSAOOff[MAX_NUM_COMPONENT]{};

    for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
    {
      for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
      {
        if (reconParams[ctuRsAddr][compIdx].modeIdc == SAO_MODE_OFF)
        {
          ++numCtusForSAOOff[compIdx];
        }
      }
    }

    if (saoEncodingRateChroma > 0.0)
    {
      for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
      {
        m_saoDisabledRate[compIdx][picTempLayer] =
          static_cast<Double>(numCtusForSAOOff[compIdx]) / static_cast<Double>(m_numCTUsPic);
      }
    }
    else if (picTempLayer == 0)
    {
      m_saoDisabledRate[COMPONENT_Y][0] =
        static_cast<Double>(numCtusForSAOOff[COMPONENT_Y] + numCtusForSAOOff[COMPONENT_Cb] +
                            numCtusForSAOOff[COMPONENT_Cr]) /
        static_cast<Double>(m_numCTUsPic * 3);
    }
  }
}

void EncSampleAdaptiveOffset::getBlkStats(ComponentID             compIdx,
                                          Int                     channelBitDepth,
                                          SaoStatData*            statsDataTypes,
                                          CPelBuf                 src,
                                          CPelBuf                 org,
                                          const SaoBoundaryAvail& avail,
                                          bool                    isCalculatePreDeblockSamples)
{
  const Int width  = static_cast<Int>(src.width);
  const Int height = static_cast<Int>(src.height);
  if (width <= 0 || height <= 0)
  {
    return;
  }

  if (static_cast<Int>(m_signLineBuf1.size()) < std::max(width, m_maxCUWidth) + 2)
  {
    const size_t bufLen = static_cast<size_t>(std::max(width, m_maxCUWidth) + 2);
    m_signLineBuf1.assign(bufLen, 0);
    m_signLineBuf2.assign(bufLen, 0);
  }

  const Int*      skipLinesR = m_skipLinesR[compIdx];
  const Int*      skipLinesB = m_skipLinesB[compIdx];
  const ptrdiff_t srcStride  = src.stride;
  const ptrdiff_t orgStride  = org.stride;

  for (Int typeIdx = 0; typeIdx < NUM_SAO_NEW_TYPES; ++typeIdx)
  {
    SaoStatData& statsData = statsDataTypes[typeIdx];
    statsData.reset();

    const Pel* srcLine = src.buf;
    const Pel* orgLine = org.buf;

    switch (typeIdx)
    {
    case SAO_TYPE_EO_0:
    {
      Int64*    diff   = statsData.diff.data() + 2;
      Int64*    count  = statsData.count.data() + 2;
      const Int endY   = avail.below ? (height - skipLinesB[typeIdx]) : height;
      const Int startX = !isCalculatePreDeblockSamples
                           ? (avail.left ? 0 : 1)
                           : (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1));
      const Int endX   = !isCalculatePreDeblockSamples
                           ? (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1))
                           : (avail.right ? width : (width - 1));

      for (Int y = 0; y < endY; ++y)
      {
        SChar signLeft = static_cast<SChar>(saoStatSgn(srcLine[startX] - srcLine[startX - 1]));
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signRight = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLine[x + 1]));
          const Int   edgeType  = signRight + signLeft;
          signLeft              = static_cast<SChar>(-signRight);
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }

      if (isCalculatePreDeblockSamples && avail.below)
      {
        const Int bStartX = avail.left ? 0 : 1;
        const Int bEndX   = avail.right ? width : (width - 1);
        for (Int y = 0; y < skipLinesB[typeIdx]; ++y)
        {
          SChar signLeft = static_cast<SChar>(saoStatSgn(srcLine[bStartX] - srcLine[bStartX - 1]));
          for (Int x = bStartX; x < bEndX; ++x)
          {
            const SChar signRight = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLine[x + 1]));
            const Int   edgeType  = signRight + signLeft;
            signLeft              = static_cast<SChar>(-signRight);
            diff[edgeType] += (orgLine[x] - srcLine[x]);
            count[edgeType]++;
          }
          srcLine += srcStride;
          orgLine += orgStride;
        }
      }
      break;
    }
    case SAO_TYPE_EO_90:
    {
      Int64*    diff       = statsData.diff.data() + 2;
      Int64*    count      = statsData.count.data() + 2;
      SChar*    signUpLine = m_signLineBuf1.data();
      const Int startX     = !isCalculatePreDeblockSamples
                               ? 0
                               : (avail.right ? (width - skipLinesR[typeIdx]) : width);
      const Int startY     = avail.above ? 0 : 1;
      const Int endX       = !isCalculatePreDeblockSamples
                               ? (avail.right ? (width - skipLinesR[typeIdx]) : width)
                               : width;
      const Int endY       = avail.below ? (height - skipLinesB[typeIdx]) : (height - 1);

      if (!avail.above)
      {
        srcLine += srcStride;
        orgLine += orgStride;
      }

      const Pel* srcLineAbove = srcLine - srcStride;
      for (Int x = startX; x < endX; ++x)
      {
        signUpLine[x] = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLineAbove[x]));
      }

      for (Int y = startY; y < endY; ++y)
      {
        const Pel* srcLineBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLineBelow[x]));
          const Int   edgeType = signDown + signUpLine[x];
          signUpLine[x]        = static_cast<SChar>(-signDown);
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }

      if (isCalculatePreDeblockSamples && avail.below)
      {
        for (Int y = 0; y < skipLinesB[typeIdx]; ++y)
        {
          const Pel* srcLineBelow = srcLine + srcStride;
          srcLineAbove            = srcLine - srcStride;
          for (Int x = 0; x < width; ++x)
          {
            const Int edgeType = saoStatSgn(srcLine[x] - srcLineBelow[x]) + saoStatSgn(srcLine[x] - srcLineAbove[x]);
            diff[edgeType] += (orgLine[x] - srcLine[x]);
            count[edgeType]++;
          }
          srcLine += srcStride;
          orgLine += orgStride;
        }
      }
      break;
    }
    case SAO_TYPE_EO_135:
    {
      Int64*    diff         = statsData.diff.data() + 2;
      Int64*    count        = statsData.count.data() + 2;
      SChar*    signUpLine   = m_signLineBuf1.data();
      SChar*    signDownLine = m_signLineBuf2.data();
      const Int startX       = !isCalculatePreDeblockSamples
                                 ? (avail.left ? 0 : 1)
                                 : (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1));
      const Int endX         = !isCalculatePreDeblockSamples
                                 ? (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1))
                                 : (avail.right ? width : (width - 1));
      const Int endY         = avail.below ? (height - skipLinesB[typeIdx]) : (height - 1);

      const Pel* srcLineBelow = srcLine + srcStride;
      for (Int x = startX; x < endX + 1; ++x)
      {
        signUpLine[x] = static_cast<SChar>(saoStatSgn(srcLineBelow[x] - srcLine[x - 1]));
      }

      const Pel* srcLineAbove    = srcLine - srcStride;
      const Int  firstLineStartX = !isCalculatePreDeblockSamples ? (avail.aboveLeft ? 0 : 1) : startX;
      const Int  firstLineEndX   = !isCalculatePreDeblockSamples ? (avail.above ? endX : 1) : endX;
      for (Int x = firstLineStartX; x < firstLineEndX; ++x)
      {
        const Int edgeType = saoStatSgn(srcLine[x] - srcLineAbove[x - 1]) - signUpLine[x + 1];
        diff[edgeType] += (orgLine[x] - srcLine[x]);
        count[edgeType]++;
      }
      srcLine += srcStride;
      orgLine += orgStride;

      for (Int y = 1; y < endY; ++y)
      {
        srcLineBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLineBelow[x + 1]));
          const Int   edgeType = signDown + signUpLine[x];
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
          signDownLine[x + 1] = static_cast<SChar>(-signDown);
        }
        signDownLine[startX] = static_cast<SChar>(saoStatSgn(srcLineBelow[startX] - srcLine[startX - 1]));

        std::swap(signUpLine, signDownLine);
        srcLine += srcStride;
        orgLine += orgStride;
      }

      if (isCalculatePreDeblockSamples && avail.below)
      {
        const Int bStartX = avail.left ? 0 : 1;
        const Int bEndX   = avail.right ? width : (width - 1);
        for (Int y = 0; y < skipLinesB[typeIdx]; ++y)
        {
          srcLineBelow = srcLine + srcStride;
          srcLineAbove = srcLine - srcStride;
          for (Int x = bStartX; x < bEndX; ++x)
          {
            const Int edgeType =
              saoStatSgn(srcLine[x] - srcLineBelow[x + 1]) + saoStatSgn(srcLine[x] - srcLineAbove[x - 1]);
            diff[edgeType] += (orgLine[x] - srcLine[x]);
            count[edgeType]++;
          }
          srcLine += srcStride;
          orgLine += orgStride;
        }
      }
      break;
    }
    case SAO_TYPE_EO_45:
    {
      Int64*    diff       = statsData.diff.data() + 2;
      Int64*    count      = statsData.count.data() + 2;
      SChar*    signUpLine = m_signLineBuf1.data() + 1;
      const Int startX     = !isCalculatePreDeblockSamples
                               ? (avail.left ? 0 : 1)
                               : (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1));
      const Int endX       = !isCalculatePreDeblockSamples
                               ? (avail.right ? (width - skipLinesR[typeIdx]) : (width - 1))
                               : (avail.right ? width : (width - 1));
      const Int endY       = avail.below ? (height - skipLinesB[typeIdx]) : (height - 1);

      const Pel* srcLineBelow = srcLine + srcStride;
      for (Int x = startX - 1; x < endX; ++x)
      {
        signUpLine[x] = static_cast<SChar>(saoStatSgn(srcLineBelow[x] - srcLine[x + 1]));
      }

      const Pel* srcLineAbove    = srcLine - srcStride;
      const Int  firstLineStartX = !isCalculatePreDeblockSamples ? (avail.above ? startX : endX) : startX;
      const Int  firstLineEndX =
        !isCalculatePreDeblockSamples ? ((!avail.right && avail.aboveRight) ? width : endX) : endX;
      for (Int x = firstLineStartX; x < firstLineEndX; ++x)
      {
        const Int edgeType = saoStatSgn(srcLine[x] - srcLineAbove[x + 1]) - signUpLine[x - 1];
        diff[edgeType] += (orgLine[x] - srcLine[x]);
        count[edgeType]++;
      }
      srcLine += srcStride;
      orgLine += orgStride;

      for (Int y = 1; y < endY; ++y)
      {
        srcLineBelow = srcLine + srcStride;
        for (Int x = startX; x < endX; ++x)
        {
          const SChar signDown = static_cast<SChar>(saoStatSgn(srcLine[x] - srcLineBelow[x - 1]));
          const Int   edgeType = signDown + signUpLine[x];
          diff[edgeType] += (orgLine[x] - srcLine[x]);
          count[edgeType]++;
          signUpLine[x - 1] = static_cast<SChar>(-signDown);
        }
        signUpLine[endX - 1] = static_cast<SChar>(saoStatSgn(srcLineBelow[endX - 1] - srcLine[endX]));
        srcLine += srcStride;
        orgLine += orgStride;
      }

      if (isCalculatePreDeblockSamples && avail.below)
      {
        const Int bStartX = avail.left ? 0 : 1;
        const Int bEndX   = avail.right ? width : (width - 1);
        for (Int y = 0; y < skipLinesB[typeIdx]; ++y)
        {
          srcLineBelow = srcLine + srcStride;
          srcLineAbove = srcLine - srcStride;
          for (Int x = bStartX; x < bEndX; ++x)
          {
            const Int edgeType =
              saoStatSgn(srcLine[x] - srcLineBelow[x - 1]) + saoStatSgn(srcLine[x] - srcLineAbove[x + 1]);
            diff[edgeType] += (orgLine[x] - srcLine[x]);
            count[edgeType]++;
          }
          srcLine += srcStride;
          orgLine += orgStride;
        }
      }
      break;
    }
    case SAO_TYPE_BO:
    {
      Int64*    diff      = statsData.diff.data();
      Int64*    count     = statsData.count.data();
      const Int startX    = !isCalculatePreDeblockSamples ? 0 : (avail.right ? (width - skipLinesR[typeIdx]) : width);
      const Int endX      = !isCalculatePreDeblockSamples ? (avail.right ? (width - skipLinesR[typeIdx]) : width) : width;
      const Int endY      = avail.below ? (height - skipLinesB[typeIdx]) : height;
      const Int shiftBits = channelBitDepth - NUM_SAO_BO_CLASSES_LOG2;

      for (Int y = 0; y < endY; ++y)
      {
        for (Int x = startX; x < endX; ++x)
        {
          const Int bandIdx = srcLine[x] >> shiftBits;
          diff[bandIdx] += (orgLine[x] - srcLine[x]);
          count[bandIdx]++;
        }
        srcLine += srcStride;
        orgLine += orgStride;
      }

      if (isCalculatePreDeblockSamples && avail.below)
      {
        for (Int y = 0; y < skipLinesB[typeIdx]; ++y)
        {
          for (Int x = 0; x < width; ++x)
          {
            const Int bandIdx = srcLine[x] >> shiftBits;
            diff[bandIdx] += (orgLine[x] - srcLine[x]);
            count[bandIdx]++;
          }
          srcLine += srcStride;
          orgLine += orgStride;
        }
      }
      break;
    }
    default:
      assert(false && "Unsupported SAO type");
      break;
    }
  }
}

Int EncSampleAdaptiveOffset::estIterOffsetFixedPoint(Int      typeIdx,
                                                int64_t  lambdaQ16,
                                                Int      offsetInput,
                                                Int64    count,
                                                Int64    diffSum,
                                                Int      shift,
                                                Int      bitIncrease,
                                                Int64&   bestDist,
                                                int64_t& bestCostQ16,
                                                Int      offsetTh)
{
  Int     iterOffset   = offsetInput;
  Int     offsetOutput = 0;
  int64_t tempMinCost  = lambdaQ16;

  while (iterOffset != 0)
  {
    Int64 tempRate = (typeIdx == SAO_TYPE_BO) ? (std::abs(iterOffset) + 2) : (std::abs(iterOffset) + 1);
    if (std::abs(iterOffset) == offsetTh)
    {
      --tempRate;
    }

    const Int     tempOffset = iterOffset * (1 << bitIncrease);
    const Int64   tempDist   = estSaoDist(count, tempOffset, diffSum, shift);
    const int64_t tempCost   = static_cast<int64_t>(tempDist) * 65536 + lambdaQ16 * static_cast<int64_t>(tempRate);
    if (tempCost < tempMinCost)
    {
      tempMinCost  = tempCost;
      offsetOutput = iterOffset;
      bestDist     = tempDist;
      bestCostQ16  = tempCost;
    }
    iterOffset = (iterOffset > 0) ? (iterOffset - 1) : (iterOffset + 1);
  }
  return offsetOutput;
}

void EncSampleAdaptiveOffset::deriveOffsetsFixedPoint(ComponentID        compIdx,
                                                  Int                channelBitDepth,
                                                  Int                typeIdc,
                                                  int64_t            lambdaQ16,
                                                  const SaoStatData& statData,
                                                  Int*               quantOffsets,
                                                  Int&               typeAuxInfo) const
{
  const Int shift    = 0;
  const Int offsetTh = getMaxOffsetQVal(channelBitDepth);

  std::memset(quantOffsets, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);

  const Int numClasses = (typeIdc == SAO_TYPE_BO) ? static_cast<Int>(NUM_SAO_BO_CLASSES)
                                                  : static_cast<Int>(NUM_SAO_EO_CLASSES);
  for (Int classIdx = 0; classIdx < numClasses; ++classIdx)
  {
    if ((typeIdc != SAO_TYPE_BO) && (classIdx == SAO_CLASS_EO_PLAIN))
    {
      continue;
    }
    if (statData.count[classIdx] == 0)
    {
      continue;
    }

    const Int64 num = statData.diff[classIdx] * (Int64(1) << (channelBitDepth - 8));
    const Int64 den = statData.count[classIdx] << m_offsetStepLog2[compIdx];
    quantOffsets[classIdx] = Clip3(-offsetTh, offsetTh, roundDivInt64(num, den));
  }

  switch (typeIdc)
  {
  case SAO_TYPE_EO_0:
  case SAO_TYPE_EO_90:
  case SAO_TYPE_EO_135:
  case SAO_TYPE_EO_45:
  {
    Int64   classDist = 0;
    int64_t classCost = 0;
    for (Int classIdx = 0; classIdx < NUM_SAO_EO_CLASSES; ++classIdx)
    {
      if ((classIdx == SAO_CLASS_EO_FULL_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_VALLEY && quantOffsets[classIdx] < 0) ||
          (classIdx == SAO_CLASS_EO_HALF_PEAK && quantOffsets[classIdx] > 0) ||
          (classIdx == SAO_CLASS_EO_FULL_PEAK && quantOffsets[classIdx] > 0))
      {
        quantOffsets[classIdx] = 0;
      }

      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = estIterOffsetFixedPoint(typeIdc,
                                                    lambdaQ16,
                                                    quantOffsets[classIdx],
                                                    statData.count[classIdx],
                                                    statData.diff[classIdx],
                                                    shift,
                                                    static_cast<Int>(m_offsetStepLog2[compIdx]),
                                                    classDist,
                                                    classCost,
                                                    offsetTh);
      }
    }
    typeAuxInfo = 0;
    break;
  }
  case SAO_TYPE_BO:
  {
    Int64   distBOClasses[NUM_SAO_BO_CLASSES]{};
    int64_t costBOClasses[NUM_SAO_BO_CLASSES]{};
    for (Int classIdx = 0; classIdx < NUM_SAO_BO_CLASSES; ++classIdx)
    {
      costBOClasses[classIdx] = lambdaQ16;
      if (quantOffsets[classIdx] != 0)
      {
        quantOffsets[classIdx] = estIterOffsetFixedPoint(typeIdc,
                                                    lambdaQ16,
                                                    quantOffsets[classIdx],
                                                    statData.count[classIdx],
                                                    statData.diff[classIdx],
                                                    shift,
                                                    static_cast<Int>(m_offsetStepLog2[compIdx]),
                                                    distBOClasses[classIdx],
                                                    costBOClasses[classIdx],
                                                    offsetTh);
      }
    }

    int64_t minCost = kMaxSaoFixedPointCost;
    for (Int band = 0; band < NUM_SAO_BO_CLASSES - 4 + 1; ++band)
    {
      const int64_t cost =
        costBOClasses[band] + costBOClasses[band + 1] + costBOClasses[band + 2] + costBOClasses[band + 3];
      if (cost < minCost)
      {
        minCost     = cost;
        typeAuxInfo = band;
      }
    }

    Int clearQuantOffset[NUM_SAO_BO_CLASSES]{};
    for (Int i = 0; i < 4; ++i)
    {
      const Int band         = (typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
      clearQuantOffset[band] = quantOffsets[band];
    }
    std::memcpy(quantOffsets, clearQuantOffset, sizeof(Int) * NUM_SAO_BO_CLASSES);
    break;
  }
  default:
    assert(false && "Unsupported SAO type");
    break;
  }
}

void EncSampleAdaptiveOffset::deriveModeNewFixedPoint(const BitDepths&                bitDepths,
                                                 Int                             ctuRsAddr,
                                                 SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                                                 const Bool*                     sliceEnabled,
                                                 const std::vector<CtuSaoStats>& blkStats,
                                                 const StaticRateTable&           rateTable,
                                                 int64_t                         lambdaYQ16,
                                                 int64_t                         lambdaCQ16,
                                                 uint32_t                        chromaWeightQ12,
                                                 SAOBlkParam&                    modeParam,
                                                 int64_t&                        modeNormCostQ16) const
{
  const UInt numberOfComponents = getNumberValidComponents(m_chromaFormatIDC);
  const bool leftAvail          = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail         = (mergeList[SAO_MERGE_ABOVE] != nullptr);

  Int64     dist[MAX_NUM_COMPONENT]{};
  Int64     modeDist[MAX_NUM_COMPONENT]{};
  SAOOffset testOffset[MAX_NUM_COMPONENT];
  Int       invQuantOffset[MAX_NUM_SAO_CLASSES]{};

  modeParam[COMPONENT_Y].modeIdc = SAO_MODE_OFF;

  //------ luma --------//
  {
    const ComponentID compIdx  = COMPONENT_Y;
    const Int         bitDepth = bitDepths.recon[CHANNEL_TYPE_LUMA];
    modeParam[compIdx].modeIdc = SAO_MODE_OFF;
    modeDist[compIdx]          = 0;
    const uint32_t offFracBits =
      StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, compIdx, modeParam[compIdx], sliceEnabled[compIdx] != 0, bitDepth);
    int64_t minCostQ16 = saoFracBitsCostQ16(offFracBits, lambdaYQ16);

    if (sliceEnabled[compIdx] != 0)
    {
      for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
      {
        testOffset[compIdx].modeIdc = SAO_MODE_NEW;
        testOffset[compIdx].typeIdc = typeIdc;

        deriveOffsetsFixedPoint(compIdx,
                           bitDepth,
                           typeIdc,
                           lambdaYQ16,
                           blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][typeIdc],
                           testOffset[compIdx].offset,
                           testOffset[compIdx].typeAuxInfo);
        invertQuantOffsets(compIdx,
                           typeIdc,
                           testOffset[compIdx].typeAuxInfo,
                           invQuantOffset,
                           testOffset[compIdx].offset);
        dist[compIdx] = getDistortion(bitDepth,
                                      testOffset[compIdx].typeIdc,
                                      testOffset[compIdx].typeAuxInfo,
                                      invQuantOffset,
                                      blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][typeIdc]);

        const uint32_t rateQ15 =
          StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, compIdx, testOffset[compIdx], sliceEnabled[compIdx] != 0, bitDepth);
        const int64_t costQ16 = static_cast<int64_t>(dist[compIdx]) * 65536 + saoFracBitsCostQ16(rateQ15, lambdaYQ16);
        if (costQ16 < minCostQ16)
        {
          minCostQ16         = costQ16;
          modeDist[compIdx]  = dist[compIdx];
          modeParam[compIdx] = testOffset[compIdx];
        }
      }
    }
  }

  //------ chroma --------//
  {
    const Int chromaBitDepth = bitDepths.recon[CHANNEL_TYPE_CHROMA];
    int64_t   costQ16        = 0;
    for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
    {
      const ComponentID component  = ComponentID(componentIndex);
      modeParam[component].modeIdc = SAO_MODE_OFF;
      modeDist[component]          = 0;
      const uint32_t fracBits =
        StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, component, modeParam[component],
                                                sliceEnabled[component] != 0, chromaBitDepth);
      costQ16 += saoFracBitsCostQ16(fracBits, lambdaCQ16);
    }

    int64_t minCostQ16 = costQ16;
    for (Int typeIdc = 0; typeIdc < NUM_SAO_NEW_TYPES; ++typeIdc)
    {
      costQ16 = 0;
      for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
      {
        const ComponentID component = ComponentID(componentIndex);
        if (sliceEnabled[component] == 0)
        {
          testOffset[component].modeIdc = SAO_MODE_OFF;
          dist[component]               = 0;
          continue;
        }
        testOffset[component].modeIdc = SAO_MODE_NEW;
        testOffset[component].typeIdc = typeIdc;

        deriveOffsetsFixedPoint(component,
                           chromaBitDepth,
                           typeIdc,
                           lambdaCQ16,
                           blkStats[static_cast<size_t>(ctuRsAddr)][component][typeIdc],
                           testOffset[component].offset,
                           testOffset[component].typeAuxInfo);
        invertQuantOffsets(component,
                           typeIdc,
                           testOffset[component].typeAuxInfo,
                           invQuantOffset,
                           testOffset[component].offset);
        dist[component] = getDistortion(chromaBitDepth,
                                        typeIdc,
                                        testOffset[component].typeAuxInfo,
                                        invQuantOffset,
                                        blkStats[static_cast<size_t>(ctuRsAddr)][component][typeIdc]);

        const uint32_t fracBits =
          StaticRateEstimator::estimateSaoOffsetFracBits(rateTable, component, testOffset[component],
                                                  sliceEnabled[component] != 0, chromaBitDepth);
        costQ16 += static_cast<int64_t>(dist[component]) * 65536 + saoFracBitsCostQ16(fracBits, lambdaCQ16);
      }

      if (costQ16 < minCostQ16)
      {
        minCostQ16 = costQ16;
        for (UInt componentIndex = COMPONENT_Cb; componentIndex < numberOfComponents; ++componentIndex)
        {
          modeDist[componentIndex]  = dist[componentIndex];
          modeParam[componentIndex] = testOffset[componentIndex];
        }
      }
    }
  }

  const int64_t  chromaDistSum = static_cast<int64_t>(modeDist[COMPONENT_Cb] + modeDist[COMPONENT_Cr]);
  const int64_t  normDistQ16   = static_cast<int64_t>(modeDist[COMPONENT_Y]) * 65536 +
                                 chromaDistSum * static_cast<int64_t>(chromaWeightQ12) * 16;
  const uint32_t blkFracBits   =
    StaticRateEstimator::estimateSaoBlkParamFracBits(rateTable, modeParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
  modeNormCostQ16 = normDistQ16 + saoFracBitsCostQ16(blkFracBits, lambdaYQ16);
}

void EncSampleAdaptiveOffset::deriveModeMergeFixedPoint(const BitDepths&                bitDepths,
                                                   Int                             ctuRsAddr,
                                                   SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                                                   const Bool*                     sliceEnabled,
                                                   const std::vector<CtuSaoStats>& blkStats,
                                                   const StaticRateTable&           rateTable,
                                                   int64_t                         lambdaYQ16,
                                                   uint32_t                        chromaWeightQ12,
                                                   SAOBlkParam&                    modeParam,
                                                   int64_t&                        modeNormCostQ16) const
{
  modeNormCostQ16             = kMaxSaoFixedPointCost;
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  const bool leftAvail         = (mergeList[SAO_MERGE_LEFT] != nullptr);
  const bool aboveAvail        = (mergeList[SAO_MERGE_ABOVE] != nullptr);
  SAOBlkParam testBlkParam;

  for (Int mergeType = 0; mergeType < NUM_SAO_MERGE_TYPES; ++mergeType)
  {
    if (mergeList[mergeType] == nullptr)
    {
      continue;
    }

    testBlkParam      = *mergeList[mergeType];
    int64_t normDistQ16 = 0;
    for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
    {
      testBlkParam[compIdx].modeIdc = SAO_MODE_MERGE;
      testBlkParam[compIdx].typeIdc = mergeType;

      const SAOOffset& mergedOffsetParam = (*mergeList[mergeType])[compIdx];
      if (mergedOffsetParam.modeIdc != SAO_MODE_OFF)
      {
        const Int64 d = getDistortion(bitDepths.recon[toChannelType(ComponentID(compIdx))],
                                      mergedOffsetParam.typeIdc,
                                      mergedOffsetParam.typeAuxInfo,
                                      mergedOffsetParam.offset,
                                      blkStats[static_cast<size_t>(ctuRsAddr)][compIdx][mergedOffsetParam.typeIdc]);
        if (compIdx == COMPONENT_Y)
        {
          normDistQ16 += static_cast<int64_t>(d) * 65536;
        }
        else
        {
          normDistQ16 += static_cast<int64_t>(d) * static_cast<int64_t>(chromaWeightQ12) * 16;
        }
      }
    }

    const uint32_t fracBits = StaticRateEstimator::estimateSaoBlkParamFracBits(
      rateTable, testBlkParam, bitDepths, sliceEnabled, leftAvail, aboveAvail, false);
    const int64_t costQ16 = normDistQ16 + saoFracBitsCostQ16(fracBits, lambdaYQ16);

    if (costQ16 < modeNormCostQ16)
    {
      modeNormCostQ16 = costQ16;
      modeParam       = testBlkParam;
    }
  }
}

void EncSampleAdaptiveOffset::decideBlkParamsFixedPoint(Picture&                        pic,
                                                   Bool*                           sliceEnabled,
                                                   const std::vector<CtuSaoStats>& blkStats,
                                                   const StaticRateTable&           rateTable,
                                                   int64_t                         lambdaYQ16,
                                                   int64_t                         lambdaCQ16,
                                                   uint32_t                        chromaWeightQ12,
                                                   SAOBlkParam*                    reconParams,
                                                   SAOBlkParam*                    codedParams,
                                                   bool                            testSAODisableAtPictureLevel)
{
  Bool      allBlksDisabled    = true;
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  for (Int compId = COMPONENT_Y; compId < numberOfComponents; ++compId)
  {
    if (sliceEnabled[compId] != 0)
    {
      allBlksDisabled = false;
    }
  }

  SAOBlkParam      modeParam;
  int64_t          totalCostQ16 = 0;
  const BitDepths& depths       = pic.slice(0).sps.bitDepths;

  for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
  {
    if (allBlksDisabled)
    {
      codedParams[ctuRsAddr].reset();
      continue;
    }

    SAOBlkParam* mergeList[NUM_SAO_MERGE_TYPES] = { nullptr };
    getMergeList(pic, ctuRsAddr, reconParams, mergeList);

    int64_t minCostQ16 = kMaxSaoFixedPointCost;
    for (Int mode = 0; mode < NUM_SAO_MODES; ++mode)
    {
      int64_t modeCostQ16 = 0;
      switch (mode)
      {
      case SAO_MODE_OFF:
        continue;
      case SAO_MODE_NEW:
        deriveModeNewFixedPoint(depths, ctuRsAddr, mergeList, sliceEnabled, blkStats, rateTable, lambdaYQ16, lambdaCQ16,
                           chromaWeightQ12, modeParam, modeCostQ16);
        break;
      case SAO_MODE_MERGE:
        deriveModeMergeFixedPoint(depths, ctuRsAddr, mergeList, sliceEnabled, blkStats, rateTable, lambdaYQ16,
                             chromaWeightQ12, modeParam, modeCostQ16);
        break;
      default:
        assert(false && "Unsupported SAO mode");
        break;
      }

      if (modeCostQ16 < minCostQ16)
      {
        minCostQ16             = modeCostQ16;
        codedParams[ctuRsAddr] = modeParam;
      }
    }

    totalCostQ16 += minCostQ16;

    reconParams[ctuRsAddr] = codedParams[ctuRsAddr];
    reconstructBlkSAOParam(reconParams[ctuRsAddr], mergeList);
    offsetCTU(ctuRsAddr, m_tempPlanes, pic, reconParams[ctuRsAddr]);
  }

  if (!allBlksDisabled && (totalCostQ16 >= 0) && testSAODisableAtPictureLevel)
  {
    for (Int ctuRsAddr = 0; ctuRsAddr < m_numCTUsPic; ++ctuRsAddr)
    {
      codedParams[ctuRsAddr].reset();
    }
    for (UInt componentIndex = 0; componentIndex < MAX_NUM_COMPONENT; ++componentIndex)
    {
      sliceEnabled[componentIndex] = false;
    }
  }
}

void EncSampleAdaptiveOffset::processPictureFixedPoint(Picture&              pic,
                                                  Bool                  sliceEnabled[MAX_NUM_COMPONENT],
                                                  const StaticRateTable& rateTable,
                                                  bool                  testSAODisableAtPictureLevel,
                                                  bool                  isPreDBFSamplesUsed)
{
  const UInt numComps = getNumberValidComponents(m_chromaFormatIDC);
  for (UInt compIdx = 0; compIdx < numComps; ++compIdx)
  {
    m_tempPlanes[compIdx].copyAndExtendBorder(pic.recBuf(ComponentID(compIdx)));
  }

  getStatistics(m_statData, pic, true, false);
  if (isPreDBFSamplesUsed)
  {
    addPreDBFStatistics(m_statData);
  }

  for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
  {
    sliceEnabled[compIdx] = (compIdx < static_cast<Int>(numComps));
  }

  const Int      sliceQp         = pic.slice(0).sliceQp;
  const Int      chromaQp        = getScaledChromaQP(sliceQp, m_chromaFormatIDC);
  const int64_t  lambdaYQ16      = static_cast<int64_t>(FixedPointRdCost::lambdaQ16(sliceQp));
  const int64_t  lambdaCQ16      = static_cast<int64_t>(FixedPointRdCost::lambdaQ16(chromaQp));
  const uint32_t chromaWeightQ12 = FixedPointRdCost::chromaWeightQ12(sliceQp);

  std::fill(m_reconParams.begin(), m_reconParams.end(), SAOBlkParam{});
  decideBlkParamsFixedPoint(pic,
                       sliceEnabled,
                       m_statData,
                       rateTable,
                       lambdaYQ16,
                       lambdaCQ16,
                       chromaWeightQ12,
                       m_reconParams.data(),
                       pic.saoBlkParams.data(),
                       testSAODisableAtPictureLevel);
}

void EncSampleAdaptiveOffset::collectCtuStatsStreaming(ChromaFormat                                   chromaFmt,
                                                       const BitDepths&                               depths,
                                                       bool                                           usePreDbfStrip,
                                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  orgCtu,
                                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  postDbfWindow,
                                                       const std::array<Position, MAX_NUM_COMPONENT>& postDbfOrig,
                                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  preDbfCtu,
                                                       const Area&                                    ctuLumaArea,
                                                       const SaoBoundaryAvail&                        postDbfAvail,
                                                       bool                                           deferRight,
                                                       bool                                           deferBelow,
                                                       CtuSaoStats&                                   outStats)
{
  const Int numComps = static_cast<Int>(getNumberValidComponents(chromaFmt));
  std::array<SChar, MAX_CU_SIZE + 4> signUpLine{};
  std::array<SChar, MAX_CU_SIZE + 4> signDownLine{};

  for (Int compIdx = 0; compIdx < numComps; ++compIdx)
  {
    const ComponentID comp = ComponentID(compIdx);
    const Area        ctuCompArea = lumaToComponent420(ctuLumaArea, comp);
    const Int         w    = static_cast<Int>(ctuCompArea.width);
    const Int         h    = static_cast<Int>(ctuCompArea.height);
    if (w <= 0 || h <= 0)
    {
      continue;
    }

    const Int relX = ctuCompArea.x - postDbfOrig[compIdx].x;
    const Int relY = ctuCompArea.y - postDbfOrig[compIdx].y;
    const Pel* postPtr =
      postDbfWindow[compIdx].buf + static_cast<ptrdiff_t>(relY) * postDbfWindow[compIdx].stride + relX;

    Int skipR[NUM_SAO_NEW_TYPES]{};
    Int skipB[NUM_SAO_NEW_TYPES]{};
    getSaoSkipLines(comp, usePreDbfStrip, skipR, skipB);

    const Int bitDepth = depths.recon[toChannelType(comp)];
    accumulatePostDbfStatsCtu(comp,
                              bitDepth,
                              w,
                              h,
                              postPtr,
                              postDbfWindow[compIdx].stride,
                              orgCtu[compIdx].buf,
                              orgCtu[compIdx].stride,
                              postDbfAvail,
                              deferRight,
                              deferBelow,
                              skipR,
                              skipB,
                              outStats[compIdx],
                              signUpLine,
                              signDownLine);

    if (usePreDbfStrip && (deferRight || deferBelow))
    {
      accumulatePreDbfStripCtu(bitDepth,
                               w,
                               h,
                               preDbfCtu[compIdx].buf,
                               preDbfCtu[compIdx].stride,
                               orgCtu[compIdx].buf,
                               orgCtu[compIdx].stride,
                               postDbfAvail,
                               deferRight,
                               deferBelow,
                               skipR,
                               skipB,
                               outStats[compIdx]);
    }
  }
}

void EncSampleAdaptiveOffset::decideSingleCtuFixedPoint(ChromaFormat           chromaFmt,
                                                        const BitDepths&       depths,
                                                        const Bool             sliceEnabled[MAX_NUM_COMPONENT],
                                                        const CtuSaoStats&     ctuStats,
                                                        const StaticRateTable& rateTable,
                                                        int64_t                lambdaYQ16,
                                                        int64_t                lambdaCQ16,
                                                        uint32_t               chromaWeightQ12,
                                                        const SAOBlkParam*     leftReconParam,
                                                        const SAOBlkParam*     aboveReconParam,
                                                        SAOBlkParam&           outCodedParam,
                                                        SAOBlkParam&           outReconParam)
{
  const Int numComps       = static_cast<Int>(getNumberValidComponents(chromaFmt));
  bool      allBlksDisable = true;
  for (Int c = 0; c < numComps; ++c)
  {
    if (sliceEnabled[c] != 0)
    {
      allBlksDisable = false;
      break;
    }
  }
  if (allBlksDisable)
  {
    outCodedParam.reset();
    outReconParam.reset();
    return;
  }

  SAOBlkParam* mergeList[NUM_SAO_MERGE_TYPES] = {
    const_cast<SAOBlkParam*>(leftReconParam),
    const_cast<SAOBlkParam*>(aboveReconParam),
  };

  SAOBlkParam modeParam;
  int64_t     modeCostNewQ16   = kMaxSaoFixedPointCost;
  int64_t     modeCostMergeQ16 = kMaxSaoFixedPointCost;
  outCodedParam.reset();

  deriveModeNewStaticFixedPoint(chromaFmt, depths, mergeList, sliceEnabled, ctuStats, rateTable,
                                lambdaYQ16, lambdaCQ16, chromaWeightQ12, modeParam, modeCostNewQ16);
  outCodedParam = modeParam;

  deriveModeMergeStaticFixedPoint(chromaFmt, depths, mergeList, sliceEnabled, ctuStats, rateTable,
                                  lambdaYQ16, chromaWeightQ12, modeParam, modeCostMergeQ16);
  if (modeCostMergeQ16 < modeCostNewQ16)
  {
    outCodedParam = modeParam;
  }

  outReconParam = outCodedParam;
  for (Int compIdx = 0; compIdx < numComps; ++compIdx)
  {
    const ComponentID comp      = ComponentID(compIdx);
    SAOOffset&        offParam  = outReconParam[comp];
    if (offParam.modeIdc == SAO_MODE_OFF)
    {
      continue;
    }
    if (offParam.modeIdc == SAO_MODE_NEW)
    {
      invertQuantOffsetsStatic(depths.recon[toChannelType(comp)], offParam.typeIdc, offParam.typeAuxInfo,
                               offParam.offset, offParam.offset);
    }
    else if (offParam.modeIdc == SAO_MODE_MERGE)
    {
      SAOBlkParam* target = mergeList[offParam.typeIdc];
      assert(target != nullptr);
      offParam = (*target)[comp];
    }
  }
}
