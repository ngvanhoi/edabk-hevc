/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "UnitTools.h"

#include <cassert>

namespace
{

const CodingUnit* lookupNeighborCU(const PictureCodingStructure& pcs,
                                   Position                      nbPos,
                                   uint32_t                      curSliceStartCtuTsAddr,
                                   uint32_t                      curTileIdx,
                                   const CodingUnit*             activeCandCU)
{
  if (nbPos.x < 0 || nbPos.y < 0 ||
      static_cast<uint32_t>(nbPos.x) >= pcs.picWidth() ||
      static_cast<uint32_t>(nbPos.y) >= pcs.picHeight())
  {
    return nullptr;
  }
  if (activeCandCU != nullptr && activeCandCU->lumaArea.contains(nbPos))
  {
    return activeCandCU;
  }
  const CodingUnit* nb = pcs.cuAtLuma(nbPos);
  if (nb == nullptr || !areSameSliceAndTile(curSliceStartCtuTsAddr, curTileIdx, *nb))
  {
    return nullptr;
  }
  return nb;
}

bool isCellAvailableInSameOrPriorCtu(const PictureCodingStructure& pcs,
                                     Position                      cellPos,
                                     Position                      refBlockAnchorInCtu,
                                     uint32_t                      curCtuRsAddr,
                                     uint32_t                      curSliceStartCtuTsAddr,
                                     uint32_t                      curTileIdx,
                                     bool                          allowAboveRightCtu,
                                     bool                          allowBelowLeftCtu,
                                     const CodingUnit*             activeCandCU)
{
  if (cellPos.x < 0 || cellPos.y < 0 ||
      static_cast<uint32_t>(cellPos.x) >= pcs.picWidth() ||
      static_cast<uint32_t>(cellPos.y) >= pcs.picHeight())
  {
    return false;
  }

  const uint32_t ctuSize       = pcs.ctuSize();
  const Position curCtuOrig    = pcs.ctuOrigin(curCtuRsAddr);
  const int32_t  curCtuCol     = curCtuOrig.x / static_cast<int32_t>(ctuSize);
  const int32_t  curCtuRow     = curCtuOrig.y / static_cast<int32_t>(ctuSize);
  const int32_t  nbCtuCol      = cellPos.x / static_cast<int32_t>(ctuSize);
  const int32_t  nbCtuRow      = cellPos.y / static_cast<int32_t>(ctuSize);

  if (nbCtuRow == curCtuRow && nbCtuCol == curCtuCol)
  {
    const uint32_t nbZ  = zOrderInCtu4x4(static_cast<uint32_t>(cellPos.x - curCtuOrig.x),
                                         static_cast<uint32_t>(cellPos.y - curCtuOrig.y));
    const uint32_t refZ = zOrderInCtu4x4(static_cast<uint32_t>(refBlockAnchorInCtu.x - curCtuOrig.x),
                                         static_cast<uint32_t>(refBlockAnchorInCtu.y - curCtuOrig.y));
    if (nbZ >= refZ)
    {
      return false;
    }
  }
  else if (nbCtuRow == curCtuRow && nbCtuCol == curCtuCol - 1)
  {
    // Left CTU is valid for Left and BelowLeft (same CTU row).
  }
  else if (nbCtuRow == curCtuRow - 1 && nbCtuCol == curCtuCol)
  {
    // Above CTU is valid for Above, AboveLeft, AboveRight.
  }
  else if (nbCtuRow == curCtuRow - 1 && nbCtuCol == curCtuCol - 1)
  {
    // Above-Left CTU is valid for AboveLeft.
  }
  else if (allowAboveRightCtu && nbCtuRow == curCtuRow - 1 && nbCtuCol == curCtuCol + 1)
  {
    // Above-Right CTU is valid for AboveRight.
  }
  else if (allowBelowLeftCtu && nbCtuRow == curCtuRow + 1 && nbCtuCol == curCtuCol - 1)
  {
    // Never valid in HEVC getPUBelowLeft (lessThanRow forbids crossing into row+1).
  }
  else
  {
    return false;
  }

  const CodingUnit* nb = lookupNeighborCU(pcs, cellPos, curSliceStartCtuTsAddr, curTileIdx, activeCandCU);
  return nb != nullptr;
}

} // namespace

void deriveIntraLumaMPM(const PictureCodingStructure& pcs,
                        Position                      puTopLeft,
                        uint32_t                      curSliceStartCtuTsAddr,
                        uint32_t                      curTileIdx,
                        const CodingUnit*             activeCandCU,
                        std::array<int32_t, 3>&       mpmOut,
                        int32_t*                      uniquePredCountOut)
{
  const CodingUnit* leftCU = lookupNeighborCU(pcs,
                                              Position(puTopLeft.x - 1, puTopLeft.y),
                                              curSliceStartCtuTsAddr,
                                              curTileIdx,
                                              activeCandCU);
  const int32_t leftDir = leftCU
                            ? static_cast<int32_t>(leftCU->puAtLuma(Position(puTopLeft.x - 1, puTopLeft.y)).lumaIntraMode)
                            : static_cast<int32_t>(DC_IDX);

  const bool        atTopCtuBoundary = (puTopLeft.y % static_cast<int32_t>(pcs.ctuSize())) == 0;
  const CodingUnit* aboveCU          = atTopCtuBoundary
                                         ? nullptr
                                         : lookupNeighborCU(pcs,
                                                            Position(puTopLeft.x, puTopLeft.y - 1),
                                                            curSliceStartCtuTsAddr,
                                                            curTileIdx,
                                                            activeCandCU);
  const int32_t aboveDir = aboveCU
                             ? static_cast<int32_t>(aboveCU->puAtLuma(Position(puTopLeft.x, puTopLeft.y - 1)).lumaIntraMode)
                             : static_cast<int32_t>(DC_IDX);

  if (leftDir == aboveDir)
  {
    if (leftDir > 1)
    {
      mpmOut[0] = leftDir;
      mpmOut[1] = ((leftDir + 29) % 32) + 2;
      mpmOut[2] = ((leftDir - 1) % 32) + 2;
    }
    else
    {
      mpmOut[0] = PLANAR_IDX;
      mpmOut[1] = DC_IDX;
      mpmOut[2] = VER_IDX;
    }
  }
  else
  {
    mpmOut[0] = leftDir;
    mpmOut[1] = aboveDir;
    if (leftDir != 0 && aboveDir != 0)
    {
      mpmOut[2] = PLANAR_IDX;
    }
    else
    {
      mpmOut[2] = (leftDir + aboveDir) < 2 ? VER_IDX : DC_IDX;
    }
  }
  if (uniquePredCountOut != nullptr)
  {
    *uniquePredCountOut = (leftDir == aboveDir) ? 1 : 2;
  }
}

uint32_t querySplitFlagContext(const PictureCodingStructure& pcs,
                               Position                      cuTopLeft,
                               uint8_t                       depth,
                               uint32_t                      curSliceStartCtuTsAddr,
                               uint32_t                      curTileIdx)
{
  const CodingUnit* leftCU  = lookupNeighborCU(pcs, Position(cuTopLeft.x - 1, cuTopLeft.y), curSliceStartCtuTsAddr, curTileIdx, nullptr);
  const CodingUnit* aboveCU = lookupNeighborCU(pcs, Position(cuTopLeft.x, cuTopLeft.y - 1), curSliceStartCtuTsAddr, curTileIdx, nullptr);

  uint32_t ctx = 0;
  if (leftCU != nullptr && leftCU->cuDepth > depth)
  {
    ++ctx;
  }
  if (aboveCU != nullptr && aboveCU->cuDepth > depth)
  {
    ++ctx;
  }
  return ctx;
}

void buildIntraRefAvailabilityFlags(const PictureCodingStructure& pcs,
                                    const Area&                   tuLumaArea,
                                    uint32_t                      curCtuRsAddr,
                                    uint32_t                      curSliceStartCtuTsAddr,
                                    uint32_t                      curTileIdx,
                                    bool*                         bNeighborFlagsOut,
                                    int32_t&                      numAvailableOut,
                                    const CodingUnit*             activeCandCU)
{
  const int32_t tuWidthInUnits  = static_cast<int32_t>(tuLumaArea.width >> 2);
  const int32_t tuHeightInUnits = static_cast<int32_t>(tuLumaArea.height >> 2);
  const int32_t leftUnits       = tuHeightInUnits * 2;
  assert(tuWidthInUnits > 0 && tuHeightInUnits > 0);

  const Position anchorLT(tuLumaArea.x, tuLumaArea.y);
  const Position anchorRT(tuLumaArea.x + static_cast<int32_t>(tuLumaArea.width) - 4, tuLumaArea.y);
  const Position anchorLB(tuLumaArea.x, tuLumaArea.y + static_cast<int32_t>(tuLumaArea.height) - 4);

  numAvailableOut = 0;

  // Above-Left (single 4x4 luma unit)
  bNeighborFlagsOut[leftUnits] = isCellAvailableInSameOrPriorCtu(
    pcs, Position(anchorLT.x - 4, anchorLT.y - 4), anchorLT, curCtuRsAddr, curSliceStartCtuTsAddr, curTileIdx, false, false, activeCandCU);
  if (bNeighborFlagsOut[leftUnits])
  {
    ++numAvailableOut;
  }

  // Above
  for (int32_t k = 0; k < tuWidthInUnits; ++k)
  {
    const bool avail = isCellAvailableInSameOrPriorCtu(
      pcs, Position(anchorLT.x + k * 4, anchorLT.y - 4), anchorLT, curCtuRsAddr, curSliceStartCtuTsAddr, curTileIdx, false, false, activeCandCU);
    bNeighborFlagsOut[leftUnits + 1 + k] = avail;
    if (avail)
    {
      ++numAvailableOut;
    }
  }

  // Above-Right
  for (int32_t k = 0; k < tuWidthInUnits; ++k)
  {
    const bool avail = isCellAvailableInSameOrPriorCtu(
      pcs, Position(anchorRT.x + (k + 1) * 4, anchorRT.y - 4), anchorRT, curCtuRsAddr, curSliceStartCtuTsAddr, curTileIdx, true, false, activeCandCU);
    bNeighborFlagsOut[leftUnits + 1 + tuWidthInUnits + k] = avail;
    if (avail)
    {
      ++numAvailableOut;
    }
  }

  // Left (ordered top-to-bottom in decreasing index from leftUnits - 1)
  for (int32_t k = 0; k < tuHeightInUnits; ++k)
  {
    const bool avail = isCellAvailableInSameOrPriorCtu(
      pcs, Position(anchorLT.x - 4, anchorLT.y + k * 4), anchorLT, curCtuRsAddr, curSliceStartCtuTsAddr, curTileIdx, false, false, activeCandCU);
    bNeighborFlagsOut[leftUnits - 1 - k] = avail;
    if (avail)
    {
      ++numAvailableOut;
    }
  }

  // Below-Left (ordered top-to-bottom in decreasing index from leftUnits - 1 - tuHeightInUnits)
  for (int32_t k = 0; k < tuHeightInUnits; ++k)
  {
    const bool avail = isCellAvailableInSameOrPriorCtu(
      pcs, Position(anchorLB.x - 4, anchorLB.y + (k + 1) * 4), anchorLB, curCtuRsAddr, curSliceStartCtuTsAddr, curTileIdx, false, false, activeCandCU);
    bNeighborFlagsOut[leftUnits - 1 - tuHeightInUnits - k] = avail;
    if (avail)
    {
      ++numAvailableOut;
    }
  }
}
