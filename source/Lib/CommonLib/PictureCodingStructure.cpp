/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "PictureCodingStructure.h"

#include <algorithm>
#include <cassert>

void PictureCodingStructure::initPicture(uint32_t picWidth,
                                         uint32_t picHeight,
                                         uint32_t ctuSize,
                                         uint32_t log2DiffMaxMinCodingBlockSize,
                                         uint32_t quadtreeTULog2MaxSize,
                                         uint32_t quadtreeTULog2MinSize)
{
  assert(ctuSize > 0 && ctuSize <= 64);
  assert((picWidth & 3u) == 0 && (picHeight & 3u) == 0);

  m_picWidth         = picWidth;
  m_picHeight        = picHeight;
  m_ctuSize          = ctuSize;
  m_log2DiffMaxMinCu = log2DiffMaxMinCodingBlockSize;
  m_minCuSize        = ctuSize >> log2DiffMaxMinCodingBlockSize;
  m_slotsPerCtuDim   = ctuSize / m_minCuSize;
  m_slotsPerCtu      = m_slotsPerCtuDim * m_slotsPerCtuDim;
  m_tuLog2MaxSize    = quadtreeTULog2MaxSize;
  m_tuLog2MinSize    = quadtreeTULog2MinSize;

  m_widthInCtus   = (picWidth + ctuSize - 1u) / ctuSize;
  m_heightInCtus  = (picHeight + ctuSize - 1u) / ctuSize;
  m_numCtus       = m_widthInCtus * m_heightInCtus;
  m_gridWidth     = picWidth >> 2;
  m_gridHeight    = picHeight >> 2;
  m_streamingMode = false;
  m_cuSlotRows    = m_heightInCtus;
  m_gridRows      = m_gridHeight;

  m_cuSlots.assign(static_cast<size_t>(m_widthInCtus) * m_cuSlotRows * m_slotsPerCtu, CodingUnit{});
  m_slotActive.assign(static_cast<size_t>(m_widthInCtus) * m_cuSlotRows * m_slotsPerCtu, 0u);
  m_activeCuGrid.assign(static_cast<size_t>(m_gridWidth) * m_gridRows, INVALID_CU_ID);

  const size_t lumaCoeffPerCtu   = static_cast<size_t>(ctuSize) * ctuSize;
  const size_t chromaCoeffPerCtu = lumaCoeffPerCtu >> 2;
  m_coeffArena[COMPONENT_Y].assign(static_cast<size_t>(m_numCtus) * lumaCoeffPerCtu, TCoeff(0));
  m_coeffArena[COMPONENT_Cb].assign(static_cast<size_t>(m_numCtus) * chromaCoeffPerCtu, TCoeff(0));
  m_coeffArena[COMPONENT_Cr].assign(static_cast<size_t>(m_numCtus) * chromaCoeffPerCtu, TCoeff(0));

  m_preFilterRec.create(picWidth, picHeight);
}

void PictureCodingStructure::initStreaming(uint32_t picWidth,
                                           uint32_t picHeight,
                                           uint32_t ctuSize,
                                           uint32_t log2DiffMaxMinCodingBlockSize,
                                           uint32_t quadtreeTULog2MaxSize,
                                           uint32_t quadtreeTULog2MinSize)
{
  assert(ctuSize > 0 && ctuSize <= 64);
  assert((picWidth & 3u) == 0 && (picHeight & 3u) == 0);

  m_picWidth         = picWidth;
  m_picHeight        = picHeight;
  m_ctuSize          = ctuSize;
  m_log2DiffMaxMinCu = log2DiffMaxMinCodingBlockSize;
  m_minCuSize        = ctuSize >> log2DiffMaxMinCodingBlockSize;
  m_slotsPerCtuDim   = ctuSize / m_minCuSize;
  m_slotsPerCtu      = m_slotsPerCtuDim * m_slotsPerCtuDim;
  m_tuLog2MaxSize    = quadtreeTULog2MaxSize;
  m_tuLog2MinSize    = quadtreeTULog2MinSize;

  m_widthInCtus   = (picWidth + ctuSize - 1u) / ctuSize;
  m_heightInCtus  = (picHeight + ctuSize - 1u) / ctuSize;
  m_numCtus       = m_widthInCtus * m_heightInCtus;
  m_gridWidth     = picWidth >> 2;
  m_gridHeight    = picHeight >> 2;
  m_streamingMode = true;
  m_cuSlotRows    = std::min<uint32_t>(m_heightInCtus, 2u);
  m_gridRows      = std::min<uint32_t>(m_gridHeight, 2u * (ctuSize >> 2));

  m_cuSlots.assign(static_cast<size_t>(m_widthInCtus) * m_cuSlotRows * m_slotsPerCtu, CodingUnit{});
  m_slotActive.assign(static_cast<size_t>(m_widthInCtus) * m_cuSlotRows * m_slotsPerCtu, 0u);
  m_activeCuGrid.assign(static_cast<size_t>(m_gridWidth) * m_gridRows, INVALID_CU_ID);

  const size_t lumaCoeffPerCtu   = static_cast<size_t>(ctuSize) * ctuSize;
  const size_t chromaCoeffPerCtu = lumaCoeffPerCtu >> 2;
  m_coeffArena[COMPONENT_Y].assign(lumaCoeffPerCtu, TCoeff(0));
  m_coeffArena[COMPONENT_Cb].assign(chromaCoeffPerCtu, TCoeff(0));
  m_coeffArena[COMPONENT_Cr].assign(chromaCoeffPerCtu, TCoeff(0));
  m_preFilterRec = PelStorage{};
}

void PictureCodingStructure::resetForNewFrame()
{
  std::fill(m_slotActive.begin(), m_slotActive.end(), static_cast<uint8_t>(0));
  std::fill(m_activeCuGrid.begin(), m_activeCuGrid.end(), INVALID_CU_ID);
  for (std::vector<TCoeff>& arena : m_coeffArena)
  {
    std::fill(arena.begin(), arena.end(), TCoeff(0));
  }
  if (!m_streamingMode)
  {
    m_preFilterRec.clear();
  }
}

Position PictureCodingStructure::ctuOrigin(uint32_t ctuRsAddr) const
{
  assert(ctuRsAddr < m_numCtus);
  const uint32_t ctuX = (ctuRsAddr % m_widthInCtus) * m_ctuSize;
  const uint32_t ctuY = (ctuRsAddr / m_widthInCtus) * m_ctuSize;
  return Position(static_cast<int32_t>(ctuX), static_cast<int32_t>(ctuY));
}

uint32_t PictureCodingStructure::computeCuId(uint32_t ctuRsAddr, Position cuTopLeft) const
{
  const Position orig   = ctuOrigin(ctuRsAddr);
  const int32_t  localX = cuTopLeft.x - orig.x;
  const int32_t  localY = cuTopLeft.y - orig.y;
  assert(localX >= 0 && localY >= 0);
  assert(static_cast<uint32_t>(localX) < m_ctuSize && static_cast<uint32_t>(localY) < m_ctuSize);
  assert((static_cast<uint32_t>(localX) % m_minCuSize) == 0);
  assert((static_cast<uint32_t>(localY) % m_minCuSize) == 0);

  const uint32_t slotX  = static_cast<uint32_t>(localX) / m_minCuSize;
  const uint32_t slotY  = static_cast<uint32_t>(localY) / m_minCuSize;
  const uint32_t ctuRow = ctuRsAddr / m_widthInCtus;
  const uint32_t ctuCol = ctuRsAddr % m_widthInCtus;
  const uint32_t rowIdx = m_streamingMode ? (ctuRow & 1u) : ctuRow;
  return (rowIdx * m_widthInCtus + ctuCol) * m_slotsPerCtu + slotY * m_slotsPerCtuDim + slotX;
}

uint32_t PictureCodingStructure::computeCoeffOffset(uint32_t ctuRsAddr, Position tbLumaTopLeft, ComponentID comp) const
{
  const Position orig   = ctuOrigin(ctuRsAddr);
  const int32_t  localX = tbLumaTopLeft.x - orig.x;
  const int32_t  localY = tbLumaTopLeft.y - orig.y;
  assert(localX >= 0 && localY >= 0);
  const uint32_t ctuLumaPels = m_ctuSize * m_ctuSize;
  const uint32_t zIdx        = zOrderInCtu4x4(static_cast<uint32_t>(localX), static_cast<uint32_t>(localY));
  const uint32_t arenaCtuIdx = m_streamingMode ? 0u : ctuRsAddr;
  if (comp == COMPONENT_Y)
  {
    return arenaCtuIdx * ctuLumaPels + zIdx * 16u;
  }
  return arenaCtuIdx * (ctuLumaPels >> 2) + zIdx * 4u;
}

void PictureCodingStructure::clearRegion(uint32_t ctuRsAddr, const Area& regionLumaArea)
{
  const Area clipped = regionLumaArea.clipTo(m_picWidth, m_picHeight);
  if (clipped.empty())
  {
    return;
  }

  const Position orig = ctuOrigin(ctuRsAddr);
  const int32_t  relX0 = std::max<int32_t>(0, clipped.x - orig.x);
  const int32_t  relY0 = std::max<int32_t>(0, clipped.y - orig.y);
  const int32_t  relX1 = std::min<int32_t>(static_cast<int32_t>(m_ctuSize), clipped.x + static_cast<int32_t>(clipped.width) - orig.x);
  const int32_t  relY1 = std::min<int32_t>(static_cast<int32_t>(m_ctuSize), clipped.y + static_cast<int32_t>(clipped.height) - orig.y);

  for (int32_t ly = relY0; ly < relY1; ly += static_cast<int32_t>(m_minCuSize))
  {
    for (int32_t lx = relX0; lx < relX1; lx += static_cast<int32_t>(m_minCuSize))
    {
      const uint32_t id = computeCuId(ctuRsAddr, Position(orig.x + lx, orig.y + ly));
      m_slotActive[id]  = 0u;
    }
  }

  const uint32_t gx0 = static_cast<uint32_t>(clipped.x) >> 2;
  const uint32_t gy0 = static_cast<uint32_t>(clipped.y) >> 2;
  const uint32_t gx1 = (static_cast<uint32_t>(clipped.x) + clipped.width) >> 2;
  const uint32_t gy1 = (static_cast<uint32_t>(clipped.y) + clipped.height) >> 2;
  for (uint32_t gy = gy0; gy < gy1; ++gy)
  {
    const uint32_t ringGy = m_streamingMode ? (gy % m_gridRows) : gy;
    for (uint32_t gx = gx0; gx < gx1; ++gx)
    {
      m_activeCuGrid[static_cast<size_t>(ringGy) * m_gridWidth + gx] = INVALID_CU_ID;
    }
  }
}

void PictureCodingStructure::publishCuLeaf(const CodingUnit& cu)
{
  const uint32_t expectedId = computeCuId(cu.ctuRsAddr, cu.lumaArea.pos());
  assert(cu.cuId == expectedId);
  assert(cu.lumaArea.x >= 0 && cu.lumaArea.y >= 0);
  assert(static_cast<uint32_t>(cu.lumaArea.x) + cu.lumaArea.width <= m_picWidth);
  assert(static_cast<uint32_t>(cu.lumaArea.y) + cu.lumaArea.height <= m_picHeight);

  m_cuSlots[expectedId]    = cu;
  m_slotActive[expectedId] = 1u;

  const uint32_t gx0 = static_cast<uint32_t>(cu.lumaArea.x) >> 2;
  const uint32_t gy0 = static_cast<uint32_t>(cu.lumaArea.y) >> 2;
  const uint32_t gx1 = (static_cast<uint32_t>(cu.lumaArea.x) + cu.lumaArea.width) >> 2;
  const uint32_t gy1 = (static_cast<uint32_t>(cu.lumaArea.y) + cu.lumaArea.height) >> 2;
  for (uint32_t gy = gy0; gy < gy1; ++gy)
  {
    const uint32_t ringGy = m_streamingMode ? (gy % m_gridRows) : gy;
    for (uint32_t gx = gx0; gx < gx1; ++gx)
    {
      m_activeCuGrid[static_cast<size_t>(ringGy) * m_gridWidth + gx] = expectedId;
    }
  }
}

void PictureCodingStructure::publishRecRegion(const Area& clippedLumaArea, CPelBuf recY, CPelBuf recCb, CPelBuf recCr)
{
  if (clippedLumaArea.empty())
  {
    return;
  }
  m_preFilterRec.subPlaneBuf(COMPONENT_Y, clippedLumaArea).copyFrom(recY);
  m_preFilterRec.subPlaneBuf(COMPONENT_Cb, clippedLumaArea).copyFrom(recCb);
  m_preFilterRec.subPlaneBuf(COMPONENT_Cr, clippedLumaArea).copyFrom(recCr);
}

const CodingUnit* PictureCodingStructure::cuAtLuma(Position pos) const
{
  if (pos.x < 0 || pos.y < 0 ||
      static_cast<uint32_t>(pos.x) >= m_picWidth ||
      static_cast<uint32_t>(pos.y) >= m_picHeight)
  {
    return nullptr;
  }
  const uint32_t gx     = static_cast<uint32_t>(pos.x) >> 2;
  const uint32_t gy     = static_cast<uint32_t>(pos.y) >> 2;
  const uint32_t ringGy = m_streamingMode ? (gy % m_gridRows) : gy;
  const uint32_t id     = m_activeCuGrid[static_cast<size_t>(ringGy) * m_gridWidth + gx];
  if (id == INVALID_CU_ID)
  {
    return nullptr;
  }
  if (m_streamingMode)
  {
    if (m_slotActive[id] == 0u || !m_cuSlots[id].lumaArea.contains(pos))
    {
      return nullptr;
    }
  }
  else
  {
    assert(m_slotActive[id] != 0u);
  }
  return &m_cuSlots[id];
}

bool PictureCodingStructure::isSlotActive(uint32_t cuId) const
{
  assert(cuId < m_slotActive.size());
  return m_slotActive[cuId] != 0u;
}

const CodingUnit& PictureCodingStructure::cuAtSlot(uint32_t cuId) const
{
  assert(isSlotActive(cuId));
  return m_cuSlots[cuId];
}

CoeffBuf PictureCodingStructure::tbCoeffsMutable(ComponentID comp, const TransformBlockSlot& slot)
{
  assert(slot.present && !slot.tbSize.empty());
  assert(static_cast<size_t>(slot.coeffOffset) + slot.tbSize.area() <= m_coeffArena[comp].size());
  return CoeffBuf(m_coeffArena[comp].data() + slot.coeffOffset,
                  static_cast<ptrdiff_t>(slot.tbSize.width),
                  slot.tbSize);
}

CCoeffBuf PictureCodingStructure::tbCoeffs(ComponentID comp, const TransformBlockSlot& slot) const
{
  assert(slot.present && !slot.tbSize.empty());
  assert(static_cast<size_t>(slot.coeffOffset) + slot.tbSize.area() <= m_coeffArena[comp].size());
  return CCoeffBuf(m_coeffArena[comp].data() + slot.coeffOffset,
                   static_cast<ptrdiff_t>(slot.tbSize.width),
                   slot.tbSize);
}

void PictureCodingStructure::traverseCtuQuadtree(uint32_t ctuRsAddr,
                                                 const SplitVisitor& onSplit,
                                                 const LeafVisitor& onLeaf) const
{
  const Position orig = ctuOrigin(ctuRsAddr);
  traverseQuadtreeNode(Area(orig.x, orig.y, m_ctuSize, m_ctuSize), 0u, onSplit, onLeaf);
}

void PictureCodingStructure::traverseQuadtreeNode(const Area& nodeArea,
                                                  uint8_t depth,
                                                  const SplitVisitor& onSplit,
                                                  const LeafVisitor& onLeaf) const
{
  if (static_cast<uint32_t>(nodeArea.x) >= m_picWidth ||
      static_cast<uint32_t>(nodeArea.y) >= m_picHeight)
  {
    return;
  }

  const bool inBounds = (static_cast<uint32_t>(nodeArea.x) + nodeArea.width <= m_picWidth) &&
                        (static_cast<uint32_t>(nodeArea.y) + nodeArea.height <= m_picHeight);
  const bool splitSignaled = inBounds && (depth < m_log2DiffMaxMinCu);

  const CodingUnit* cu = cuAtLuma(nodeArea.pos());
  assert(cu != nullptr);

  if (!inBounds || cu->cuDepth > depth)
  {
    if (onSplit)
    {
      onSplit(nodeArea, depth, splitSignaled);
    }
    const uint32_t half = nodeArea.width >> 1;
    assert(half >= m_minCuSize);
    traverseQuadtreeNode(Area(nodeArea.x, nodeArea.y, half, half), static_cast<uint8_t>(depth + 1u), onSplit, onLeaf);
    traverseQuadtreeNode(Area(nodeArea.x + static_cast<int32_t>(half), nodeArea.y, half, half), static_cast<uint8_t>(depth + 1u), onSplit, onLeaf);
    traverseQuadtreeNode(Area(nodeArea.x, nodeArea.y + static_cast<int32_t>(half), half, half), static_cast<uint8_t>(depth + 1u), onSplit, onLeaf);
    traverseQuadtreeNode(Area(nodeArea.x + static_cast<int32_t>(half), nodeArea.y + static_cast<int32_t>(half), half, half), static_cast<uint8_t>(depth + 1u), onSplit, onLeaf);
    return;
  }

  assert(cu->cuDepth == depth && cu->lumaArea == nodeArea);
  if (onLeaf)
  {
    onLeaf(*cu, splitSignaled);
  }
}
