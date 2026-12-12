/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "NALWriter.h"

#include <algorithm>
#include <cassert>

NalUnitPacket writeNaluContent(NalUnitType                 type,
                               const std::vector<uint8_t>& rbsp,
                               UInt                        temporalId,
                               UInt                        layerId)
{
  NalUnitPacket pkt;
  pkt.type       = type;
  pkt.temporalId = temporalId;
  pkt.layerId    = layerId;

  pkt.nalUnitData.reserve(2 + rbsp.size() + 16);

  const uint8_t hdr0 = static_cast<uint8_t>(((static_cast<UInt>(type) & 0x3Fu) << 1) | ((layerId >> 5) & 0x1u));
  const uint8_t hdr1 = static_cast<uint8_t>(((layerId & 0x1Fu) << 3) | ((temporalId + 1u) & 0x7u));
  pkt.nalUnitData.push_back(hdr0);
  pkt.nalUnitData.push_back(hdr1);

  Int zeroCount = 0;
  for (uint8_t v : rbsp)
  {
    if (zeroCount == 2 && v <= 3u)
    {
      pkt.nalUnitData.push_back(3u);
      zeroCount = 0;
    }
    zeroCount = (v == 0u) ? (zeroCount + 1) : 0;
    pkt.nalUnitData.push_back(v);
  }

  if (zeroCount > 0)
  {
    pkt.nalUnitData.push_back(3u);
  }
  return pkt;
}

void applyCabacZeroWordPadding(const SequenceParams& sps,
                               std::size_t           binCountsInNalUnits,
                               std::size_t           numBytesInVclNalUnits,
                               std::vector<uint8_t>& nalUnitData,
                               bool                  enabled)
{
  const Int subWidthShift  = (sps.chromaFormat == CHROMA_420 || sps.chromaFormat == CHROMA_422) ? 1 : 0;
  const Int subHeightShift = (sps.chromaFormat == CHROMA_420) ? 1 : 0;
  const Int log2SubSizeC   = subWidthShift + subHeightShift;

  const UInt log2MinCu = sps.ctuWidth > 0 ? [&]() {
    UInt cu   = sps.ctuWidth >> sps.log2DiffMaxMinCodingBlockSize;
    UInt log2 = 0;
    while (cu > 1u)
    {
      cu >>= 1u;
      ++log2;
    }
    return log2;
  }() : 3u;
  const Int minCuSize    = 1 << log2MinCu;
  const Int paddedWidth  = ((sps.picWidth + minCuSize - 1) / minCuSize) * minCuSize;
  const Int paddedHeight = ((sps.picHeight + minCuSize - 1) / minCuSize) * minCuSize;

  const Int bitDepthY  = sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
  const Int bitDepthC  = sps.bitDepths.recon[CHANNEL_TYPE_CHROMA];
  const Int chromaBits = (sps.chromaFormat == CHROMA_400) ? 0 : ((2 * bitDepthC) >> log2SubSizeC);
  const int64_t rawBits = static_cast<int64_t>(paddedWidth) *
                          static_cast<int64_t>(paddedHeight) *
                          static_cast<int64_t>(bitDepthY + chromaBits);

  const std::size_t threshold = (32 / 3) * numBytesInVclNalUnits + static_cast<std::size_t>(rawBits / 32);
  if (binCountsInNalUnits >= threshold)
  {
    const std::size_t targetBytes = ((binCountsInNalUnits - static_cast<std::size_t>(rawBits / 32)) * 3 + 31) / 32;
    if (targetBytes > numBytesInVclNalUnits && enabled)
    {
      const std::size_t addBytes = targetBytes - numBytesInVclNalUnits;
      const std::size_t numWords = (addBytes + 2) / 3;
      for (std::size_t i = 0; i < numWords; ++i)
      {
        nalUnitData.push_back(0u);
        nalUnitData.push_back(0u);
        nalUnitData.push_back(3u);
      }
    }
  }
}

std::vector<UInt> writeAnnexB(std::ostream& out, const std::vector<NalUnitPacket>& accessUnit)
{
  static const uint8_t startCodePrefix[4] = { 0u, 0u, 0u, 1u };
  std::vector<UInt>    sizes;
  sizes.reserve(accessUnit.size());

  for (size_t i = 0; i < accessUnit.size(); ++i)
  {
    const NalUnitPacket& nalu = accessUnit[i];
    const bool           useFourByteStart =
      (i == 0 || nalu.type == NAL_UNIT_VPS || nalu.type == NAL_UNIT_SPS || nalu.type == NAL_UNIT_PPS);
    const UInt prefixBytes = useFourByteStart ? 4u : 3u;
    out.write(reinterpret_cast<const char*>(startCodePrefix + (4u - prefixBytes)), prefixBytes);
    if (!nalu.nalUnitData.empty())
    {
      out.write(reinterpret_cast<const char*>(nalu.nalUnitData.data()),
                static_cast<std::streamsize>(nalu.nalUnitData.size()));
    }
    sizes.push_back(prefixBytes + static_cast<UInt>(nalu.nalUnitData.size()));
  }
  return sizes;
}
