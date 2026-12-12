/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_PICTURECODINGSTRUCTURE_H
#define EDABK_HEVC_COMMONLIB_PICTURECODINGSTRUCTURE_H

#include "Buffer.h"
#include "Unit.h"

#include <cstdint>
#include <functional>
#include <vector>

class PictureCodingStructure
{
public:
  void initPicture(uint32_t picWidth,
                   uint32_t picHeight,
                   uint32_t ctuSize = 64,
                   uint32_t log2DiffMaxMinCodingBlockSize = 3,
                   uint32_t quadtreeTULog2MaxSize = 5,
                   uint32_t quadtreeTULog2MinSize = 2);
  void initStreaming(uint32_t picWidth,
                     uint32_t picHeight,
                     uint32_t ctuSize = 64,
                     uint32_t log2DiffMaxMinCodingBlockSize = 3,
                     uint32_t quadtreeTULog2MaxSize = 5,
                     uint32_t quadtreeTULog2MinSize = 2);
  void resetForNewFrame();

  uint32_t picWidth() const { return m_picWidth; }
  uint32_t picHeight() const { return m_picHeight; }
  uint32_t ctuSize() const { return m_ctuSize; }
  uint32_t minCuSize() const { return m_minCuSize; }
  uint32_t widthInCtus() const { return m_widthInCtus; }
  uint32_t heightInCtus() const { return m_heightInCtus; }
  uint32_t numCtus() const { return m_numCtus; }
  uint32_t log2DiffMaxMinCu() const { return m_log2DiffMaxMinCu; }

  Position ctuOrigin(uint32_t ctuRsAddr) const;
  uint32_t computeCuId(uint32_t ctuRsAddr, Position cuTopLeft) const;
  uint32_t computeCoeffOffset(uint32_t ctuRsAddr, Position tbLumaTopLeft, ComponentID comp) const;

  void clearRegion(uint32_t ctuRsAddr, const Area& regionLumaArea);
  void publishCuLeaf(const CodingUnit& cu);
  void publishRecRegion(const Area& clippedLumaArea, CPelBuf recY, CPelBuf recCb, CPelBuf recCr);

  const CodingUnit* cuAtLuma(Position pos) const;
  bool              isSlotActive(uint32_t cuId) const;
  const CodingUnit& cuAtSlot(uint32_t cuId) const;

  CoeffBuf  tbCoeffsMutable(ComponentID comp, const TransformBlockSlot& slot);
  CCoeffBuf tbCoeffs(ComponentID comp, const TransformBlockSlot& slot) const;

  PelStorage&       preFilterRec() { return m_preFilterRec; }
  const PelStorage& preFilterRec() const { return m_preFilterRec; }

  using SplitVisitor = std::function<void(const Area& nodeArea, uint8_t depth, bool splitSignaled)>;
  using LeafVisitor  = std::function<void(const CodingUnit& cu, bool splitSignaled)>;

  void traverseCtuQuadtree(uint32_t ctuRsAddr, const SplitVisitor& onSplit, const LeafVisitor& onLeaf) const;

private:
  void traverseQuadtreeNode(const Area& nodeArea, uint8_t depth, const SplitVisitor& onSplit, const LeafVisitor& onLeaf) const;

  uint32_t m_picWidth         = 0;
  uint32_t m_picHeight        = 0;
  uint32_t m_ctuSize          = 64;
  uint32_t m_minCuSize        = 8;
  uint32_t m_slotsPerCtuDim   = 8;
  uint32_t m_slotsPerCtu      = 64;
  uint32_t m_widthInCtus      = 0;
  uint32_t m_heightInCtus     = 0;
  uint32_t m_numCtus          = 0;
  uint32_t m_gridWidth        = 0;
  uint32_t m_gridHeight       = 0;
  uint32_t m_log2DiffMaxMinCu = 3;
  uint32_t m_tuLog2MaxSize    = 5;
  uint32_t m_tuLog2MinSize    = 2;
  bool     m_streamingMode    = false;
  uint32_t m_cuSlotRows       = 0;
  uint32_t m_gridRows         = 0;

  std::vector<CodingUnit>                   m_cuSlots;
  std::vector<uint8_t>                      m_slotActive;
  std::vector<uint32_t>                     m_activeCuGrid;
  std::array<std::vector<TCoeff>, MAX_NUM_COMPONENT> m_coeffArena;
  PelStorage                                m_preFilterRec;
};

#endif // EDABK_HEVC_COMMONLIB_PICTURECODINGSTRUCTURE_H
