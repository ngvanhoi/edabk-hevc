/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_PICTURE_H
#define EDABK_HEVC_COMMONLIB_PICTURE_H

#include "Buffer.h"
#include "CommonDef.h"
#include "PictureCodingStructure.h"
#include "SampleAdaptiveOffset.h"
#include "Slice.h"

#include <array>
#include <vector>

struct TileInfo
{
  UInt firstCtuRsAddr = 0;
  UInt widthInCtus    = 0;
  UInt heightInCtus   = 0;
};

class Picture
{
public:
  Int          picWidth     = 0;
  Int          picHeight    = 0;
  UInt         ctuWidth     = 64;
  UInt         ctuHeight    = 64;
  UInt         widthInCtus  = 0;
  UInt         heightInCtus = 0;
  UInt         numCtus      = 0;
  ChromaFormat chromaFormat = CHROMA_420;

  std::vector<UInt>     ctuTsToRsAddrMap;
  std::vector<UInt>     ctuRsToTsAddrMap;
  std::vector<UInt>     tileIdxMap;
  std::vector<TileInfo> tiles;
  std::vector<UInt>     ctuSliceIdx;

  std::array<SaoPaddedPlane, MAX_NUM_COMPONENT> orgPlanes;
  std::array<SaoPaddedPlane, MAX_NUM_COMPONENT> recPlanes;
  PictureCodingStructure                        pcs;
  std::vector<SAOBlkParam>                      saoBlkParams;
  std::vector<Slice>                            slices;

  void create(const SequenceParams& sps, const PictureParams& pps);
  void createReconOnly(const SequenceParams& sps, const PictureParams& pps);
  void prepareReconOutputFrom(const Picture& src);
  void createStreaming(const SequenceParams& sps, const PictureParams& pps);
  void resetForNewFrame(const SequenceParams& sps, const PictureParams& pps);
  void destroy();

  bool             getSAOMergeAvailability(Int currAddr, Int mergeAddr) const;
  SaoBoundaryAvail deriveLoopFilterBoundaryAvail(Int ctuRsAddr) const;
  UInt             substreamForCtuAddr(UInt ctuAddr, bool addrInRaster, const Slice& slice) const;

  CPelBuf         orgBuf(ComponentID comp) const { return orgPlanes[comp].view(); }
  PelBuf          orgBuf(ComponentID comp) { return orgPlanes[comp].view(); }
  PelBuf          recBuf(ComponentID comp) { return recPlanes[comp].view(); }
  CPelBuf         recBuf(ComponentID comp) const { return recPlanes[comp].view(); }

  Slice&       slice(size_t idx = 0) { return slices[idx]; }
  const Slice& slice(size_t idx = 0) const { return slices[idx]; }
  const Slice& sliceForCtu(UInt ctuRsAddr) const;
  Slice&       sliceForCtu(UInt ctuRsAddr);
};

#endif
