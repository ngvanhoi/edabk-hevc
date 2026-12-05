/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "Picture.h"

#include "ChromaFormat.h"

#include <cassert>

void Picture::create(const SequenceParams& sps, const PictureParams& pps)
{
  destroy();

  picWidth     = sps.picWidth;
  picHeight    = sps.picHeight;
  ctuWidth     = sps.ctuWidth;
  ctuHeight    = sps.ctuHeight;
  chromaFormat = sps.chromaFormat;
  widthInCtus  = (static_cast<UInt>(picWidth) + ctuWidth - 1u) / ctuWidth;
  heightInCtus = (static_cast<UInt>(picHeight) + ctuHeight - 1u) / ctuHeight;
  numCtus      = widthInCtus * heightInCtus;

  ctuTsToRsAddrMap.resize(numCtus);
  ctuRsToTsAddrMap.resize(numCtus);
  tileIdxMap.assign(numCtus, 0u);
  for (UInt i = 0; i < numCtus; ++i)
  {
    ctuTsToRsAddrMap[i] = i;
    ctuRsToTsAddrMap[i] = i;
  }
  tiles = { TileInfo{ 0u, widthInCtus, heightInCtus } };
  ctuSliceIdx.assign(numCtus, 0u);

  const UInt numComps = getNumberValidComponents(chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp = ComponentID(c);
    const UInt        csx  = getComponentScaleX(comp, chromaFormat);
    const UInt        csy  = getComponentScaleY(comp, chromaFormat);
    const UInt        w    = static_cast<UInt>(picWidth) >> csx;
    const UInt        h    = static_cast<UInt>(picHeight) >> csy;
    orgPlanes[c].allocate(w, h);
    recPlanes[c].allocate(w, h);
  }

  pcs.initPicture(static_cast<uint32_t>(picWidth),
                  static_cast<uint32_t>(picHeight),
                  static_cast<uint32_t>(ctuWidth),
                  static_cast<uint32_t>(sps.log2DiffMaxMinCodingBlockSize),
                  static_cast<uint32_t>(sps.quadtreeTULog2MaxSize),
                  static_cast<uint32_t>(sps.quadtreeTULog2MinSize));

  saoBlkParams.resize(numCtus);
  slices.resize(1);
  slices[0].sps                         = sps;
  slices[0].pps                         = pps;
  slices[0].sliceIdx                    = 0;
  slices[0].sliceCurStartCtuTsAddr      = 0;
  slices[0].sliceCurEndCtuTsAddr        = numCtus;
  slices[0].sliceSegmentCurStartCtuTsAddr = 0;
  slices[0].sliceSegmentCurEndCtuTsAddr = numCtus;
}

void Picture::destroy()
{
  for (SaoPaddedPlane& p : orgPlanes)
  {
    p.release();
  }
  for (SaoPaddedPlane& p : recPlanes)
  {
    p.release();
  }
  ctuTsToRsAddrMap.clear();
  ctuRsToTsAddrMap.clear();
  tileIdxMap.clear();
  tiles.clear();
  ctuSliceIdx.clear();
  saoBlkParams.clear();
  slices.clear();
  numCtus = 0;
}

const Slice& Picture::sliceForCtu(UInt ctuRsAddr) const
{
  const UInt sIdx = (ctuRsAddr < ctuSliceIdx.size()) ? ctuSliceIdx[ctuRsAddr] : 0u;
  return slices[sIdx < slices.size() ? sIdx : 0u];
}

Slice& Picture::sliceForCtu(UInt ctuRsAddr)
{
  const UInt sIdx = (ctuRsAddr < ctuSliceIdx.size()) ? ctuSliceIdx[ctuRsAddr] : 0u;
  return slices[sIdx < slices.size() ? sIdx : 0u];
}

bool Picture::getSAOMergeAvailability(Int currAddr, Int mergeAddr) const
{
  const Slice& currSlice = sliceForCtu(static_cast<UInt>(currAddr));
  const bool   inSlice   = (static_cast<UInt>(mergeAddr) >= ctuTsToRsAddrMap[currSlice.sliceCurStartCtuTsAddr]);
  const bool   inTile    = (tileIdxMap[static_cast<size_t>(mergeAddr)] == tileIdxMap[static_cast<size_t>(currAddr)]);
  return inSlice && inTile;
}

SaoBoundaryAvail Picture::deriveLoopFilterBoundaryAvail(Int ctuRsAddr) const
{
  SaoBoundaryAvail avail;
  const Int        wInCtus = static_cast<Int>(widthInCtus);
  const Int        total   = static_cast<Int>(numCtus);

  avail.left       = (ctuRsAddr % wInCtus != 0);
  avail.right      = (ctuRsAddr % wInCtus != wInCtus - 1);
  avail.above      = (ctuRsAddr >= wInCtus);
  avail.below      = (ctuRsAddr < total - wInCtus);
  avail.aboveLeft  = avail.above && avail.left;
  avail.aboveRight = avail.above && avail.right;
  avail.belowLeft  = avail.below && avail.left;
  avail.belowRight = avail.below && avail.right;

  const Slice& currSlice        = sliceForCtu(static_cast<UInt>(ctuRsAddr));
  const UInt   currSliceStartTs = currSlice.sliceCurStartCtuTsAddr;

  if (avail.left)
  {
    const Slice& s = sliceForCtu(static_cast<UInt>(ctuRsAddr - 1));
    avail.left     = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? currSlice.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.above)
  {
    const Slice& s = sliceForCtu(static_cast<UInt>(ctuRsAddr - wInCtus));
    avail.above    = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? currSlice.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.right)
  {
    const Slice& s = sliceForCtu(static_cast<UInt>(ctuRsAddr + 1));
    avail.right    = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? s.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.below)
  {
    const Slice& s = sliceForCtu(static_cast<UInt>(ctuRsAddr + wInCtus));
    avail.below    = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? s.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.aboveLeft)
  {
    const Slice& s  = sliceForCtu(static_cast<UInt>(ctuRsAddr - wInCtus - 1));
    avail.aboveLeft = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? currSlice.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.belowRight)
  {
    const Slice& s   = sliceForCtu(static_cast<UInt>(ctuRsAddr + wInCtus + 1));
    avail.belowRight = (currSliceStartTs != s.sliceCurStartCtuTsAddr) ? s.lfCrossSliceBoundaryFlag : true;
  }
  if (avail.aboveRight)
  {
    const Slice& s             = sliceForCtu(static_cast<UInt>(ctuRsAddr - wInCtus + 1));
    const UInt   otherStartTs  = s.sliceCurStartCtuTsAddr;
    avail.aboveRight           = (currSliceStartTs == otherStartTs)
                                   ? true
                                   : ((currSliceStartTs > otherStartTs) ? currSlice.lfCrossSliceBoundaryFlag
                                                                        : s.lfCrossSliceBoundaryFlag);
  }
  if (avail.belowLeft)
  {
    const Slice& s             = sliceForCtu(static_cast<UInt>(ctuRsAddr + wInCtus - 1));
    const UInt   otherStartTs  = s.sliceCurStartCtuTsAddr;
    avail.belowLeft            = (currSliceStartTs == otherStartTs)
                                   ? true
                                   : ((currSliceStartTs > otherStartTs) ? currSlice.lfCrossSliceBoundaryFlag
                                                                        : s.lfCrossSliceBoundaryFlag);
  }

  if (!currSlice.pps.loopFilterAcrossTilesEnabled)
  {
    const UInt currTile = tileIdxMap[static_cast<size_t>(ctuRsAddr)];
    avail.left          = avail.left && (tileIdxMap[static_cast<size_t>(ctuRsAddr - 1)] == currTile);
    avail.above         = avail.above && (tileIdxMap[static_cast<size_t>(ctuRsAddr - wInCtus)] == currTile);
    avail.right         = avail.right && (tileIdxMap[static_cast<size_t>(ctuRsAddr + 1)] == currTile);
    avail.below         = avail.below && (tileIdxMap[static_cast<size_t>(ctuRsAddr + wInCtus)] == currTile);
    avail.aboveLeft     = avail.aboveLeft && (tileIdxMap[static_cast<size_t>(ctuRsAddr - wInCtus - 1)] == currTile);
    avail.aboveRight    = avail.aboveRight && (tileIdxMap[static_cast<size_t>(ctuRsAddr - wInCtus + 1)] == currTile);
    avail.belowLeft     = avail.belowLeft && (tileIdxMap[static_cast<size_t>(ctuRsAddr + wInCtus - 1)] == currTile);
    avail.belowRight    = avail.belowRight && (tileIdxMap[static_cast<size_t>(ctuRsAddr + wInCtus + 1)] == currTile);
  }

  return avail;
}

UInt Picture::substreamForCtuAddr(UInt ctuAddr, bool addrInRaster, const Slice& s) const
{
  const bool wppEnabled = s.pps.entropyCodingSyncEnabled;
  if ((wppEnabled && heightInCtus > 1u) || (tiles.size() > 1u))
  {
    const UInt ctuRsAddr = addrInRaster ? ctuAddr : ctuTsToRsAddrMap[ctuAddr];
    const UInt tileIndex = tileIdxMap[ctuRsAddr];
    if (wppEnabled)
    {
      const UInt      numTileCols = static_cast<UInt>(s.pps.numTileColumnsMinus1 + 1);
      const TileInfo& tile        = tiles[tileIndex];
      const UInt      tileY       = tile.firstCtuRsAddr / widthInCtus;
      const UInt      ctuLine     = ctuRsAddr / widthInCtus;
      const UInt      tileBase    = (tileY * numTileCols) + (tile.heightInCtus * (tileIndex % numTileCols));
      return tileBase + (ctuLine - tileY);
    }
    return tileIndex;
  }
  return 0u;
}
