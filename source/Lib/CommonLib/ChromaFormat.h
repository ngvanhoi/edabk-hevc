/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_CHROMAFORMAT_H
#define EDABK_HEVC_COMMONLIB_CHROMAFORMAT_H

#include "CommonDef.h"
#include "ContextTables.h"
#include "Rom.h"

#include <cstdlib>
#include <iostream>

static inline ChannelType toChannelType(const ComponentID id)
{
  return (id == COMPONENT_Y) ? CHANNEL_TYPE_LUMA : CHANNEL_TYPE_CHROMA;
}

static inline Bool isLuma(const ComponentID id)
{
  return (id == COMPONENT_Y);
}

static inline Bool isLuma(const ChannelType id)
{
  return (id == CHANNEL_TYPE_LUMA);
}

static inline Bool isChroma(const ComponentID id)
{
  return (id != COMPONENT_Y);
}

static inline Bool isChroma(const ChannelType id)
{
  return (id != CHANNEL_TYPE_LUMA);
}

static inline UInt getChannelTypeScaleX(const ChannelType id, const ChromaFormat fmt)
{
  return (isLuma(id) || (fmt == CHROMA_444)) ? 0u : 1u;
}

static inline UInt getChannelTypeScaleY(const ChannelType id, const ChromaFormat fmt)
{
  return (isLuma(id) || (fmt != CHROMA_420)) ? 0u : 1u;
}

static inline UInt getComponentScaleX(const ComponentID id, const ChromaFormat fmt)
{
  return getChannelTypeScaleX(toChannelType(id), fmt);
}

static inline UInt getComponentScaleY(const ComponentID id, const ChromaFormat fmt)
{
  return getChannelTypeScaleY(toChannelType(id), fmt);
}

static inline UInt getNumberValidChannelTypes(const ChromaFormat fmt)
{
  return (fmt == CHROMA_400) ? 1u : static_cast<UInt>(MAX_NUM_CHANNEL_TYPE);
}

static inline UInt getNumberValidComponents(const ChromaFormat fmt)
{
  return (fmt == CHROMA_400) ? 1u : static_cast<UInt>(MAX_NUM_COMPONENT);
}

static inline ComponentID getFirstComponentOfChannel(const ChannelType id)
{
  return isLuma(id) ? COMPONENT_Y : COMPONENT_Cb;
}

static inline UInt getTotalSamples(const UInt width, const UInt height, const ChromaFormat format)
{
  const UInt samplesPerChannel = width * height;
  switch (format)
  {
    case CHROMA_400: return samplesPerChannel;
    case CHROMA_420: return (samplesPerChannel * 3u) >> 1u;
    case CHROMA_422: return samplesPerChannel * 2u;
    case CHROMA_444: return samplesPerChannel * 3u;
    default:
      std::cerr << "ERROR: Unrecognised chroma format in getTotalSamples()" << std::endl;
      std::exit(1);
  }
}

static inline Bool enable4ChromaPUsInIntraNxNCU(const ChromaFormat chFmt)
{
  return (chFmt == CHROMA_444);
}

static inline UInt getChromasCorrespondingPULumaIdx(const UInt         lumaZOrderIdxInCtu,
                                                    const ChromaFormat chFmt,
                                                    const Int          partsPerMinCU)
{
  return enable4ChromaPUsInIntraNxNCU(chFmt) ? lumaZOrderIdxInCtu : (lumaZOrderIdxInCtu & (~(partsPerMinCU - 1)));
}

static inline UInt getMaxCUDepthOffset(const ChromaFormat chFmt, const UInt quadtreeTULog2MinSize)
{
  return (chFmt == CHROMA_422 && quadtreeTULog2MinSize > 2u) ? 1u : 0u;
}

static inline Bool filterIntraReferenceSamples(const ChannelType  chType,
                                               const ChromaFormat chFmt,
                                               const Bool         intraReferenceSmoothingDisabled)
{
  return (!intraReferenceSmoothingDisabled) && (isLuma(chType) || (chFmt == CHROMA_444));
}

static inline Int getTransformShift(const Int channelBitDepth, const UInt uiLog2TrSize, const Int maxLog2TrDynamicRange)
{
  return maxLog2TrDynamicRange - channelBitDepth - static_cast<Int>(uiLog2TrSize);
}

static inline Int getScaledChromaQP(Int unscaledChromaQP, const ChromaFormat chFmt)
{
  return g_aucChromaScale[chFmt][Clip3(0, (chromaQPMappingTableSize - 1), unscaledChromaQP)];
}

static inline Int getScalingListType(const PredMode predMode, const ComponentID compID)
{
  return ((predMode != MODE_INTER) ? 0 : MAX_NUM_COMPONENT) + compID;
}

static inline Void getLastSignificantContextParameters(const ComponentID component,
                                                       const Int         width,
                                                       const Int         height,
                                                       Int&              result_offsetX,
                                                       Int&              result_offsetY,
                                                       Int&              result_shiftX,
                                                       Int&              result_shiftY)
{
  const UInt convertedWidth  = g_aucConvertToBit[width];
  const UInt convertedHeight = g_aucConvertToBit[height];

  result_offsetX = isChroma(component) ? 0 : ((convertedWidth * 3) + ((convertedWidth + 1) >> 2));
  result_offsetY = isChroma(component) ? 0 : ((convertedHeight * 3) + ((convertedHeight + 1) >> 2));
  result_shiftX  = isChroma(component) ? convertedWidth : ((convertedWidth + 3) >> 2);
  result_shiftY  = isChroma(component) ? convertedHeight : ((convertedHeight + 3) >> 2);
}

static inline UInt getSignificanceMapContextOffset(const ComponentID component)
{
  static const UInt table[MAX_NUM_CHANNEL_TYPE] = { FIRST_SIG_FLAG_CTX_LUMA, FIRST_SIG_FLAG_CTX_CHROMA };
  return table[toChannelType(component)];
}

static inline UInt getContextSetIndex(const ComponentID component,
                                      const UInt        subsetIndex,
                                      const Bool        foundACoefficientGreaterThan1)
{
  static const UInt table[MAX_NUM_CHANNEL_TYPE] = { FIRST_CTX_SET_LUMA, FIRST_CTX_SET_CHROMA };
  const UInt notFirstSubsetOffset     = (isLuma(component) && (subsetIndex > 0)) ? 2u : 0u;
  const UInt foundAGreaterThan1Offset = foundACoefficientGreaterThan1 ? 1u : 0u;
  return table[toChannelType(component)] + notFirstSubsetOffset + foundAGreaterThan1Offset;
}

static inline UInt getCBFContextOffset(const ComponentID component)
{
  static const UInt table[MAX_NUM_CHANNEL_TYPE] = { FIRST_CBF_CTX_LUMA, FIRST_CBF_CTX_CHROMA };
  return table[toChannelType(component)];
}

#endif
