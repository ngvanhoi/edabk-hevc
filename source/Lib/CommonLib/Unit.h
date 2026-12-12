/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_UNIT_H
#define EDABK_HEVC_COMMONLIB_UNIT_H

#include "Area.h"
#include "CommonDef.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <vector>

inline constexpr uint32_t INVALID_CU_ID = 0xFFFFFFFFu;

struct PredictionUnit
{
  Area    lumaArea;
  uint8_t lumaIntraMode = static_cast<uint8_t>(DC_IDX);
};

struct TransformBlockSlot
{
  bool     present       = false;
  bool     cbf           = false;
  bool     transformSkip = false;
  uint32_t coeffOffset   = 0;
  Size     tbSize;
};

struct RQTNode
{
  Area    lumaArea;
  int16_t parentIdx     = -1;
  uint8_t trDepth       = 0;
  bool    isSplit       = false;
  bool    splitSignaled = false;
  std::array<int16_t, 4>                           childIdx = { -1, -1, -1, -1 };
  std::array<TransformBlockSlot, MAX_NUM_COMPONENT> tb;
};

class RQTTree
{
public:
  std::vector<RQTNode> nodes;

  const TransformBlockSlot* findActiveTB(int16_t nodeIdx, ComponentID comp) const
  {
    assert(nodeIdx >= 0 && static_cast<size_t>(nodeIdx) < nodes.size());
    const RQTNode& node = nodes[static_cast<size_t>(nodeIdx)];
    if (node.tb[comp].present)
    {
      return &node.tb[comp];
    }
    if (!node.isSplit)
    {
      assert(comp != COMPONENT_Y && node.parentIdx >= 0);
      const RQTNode& parent = nodes[static_cast<size_t>(node.parentIdx)];
      assert(parent.tb[comp].present);
      return &parent.tb[comp];
    }
    return nullptr;
  }

  bool effectiveCbf(int16_t nodeIdx, ComponentID comp) const
  {
    assert(nodeIdx >= 0 && static_cast<size_t>(nodeIdx) < nodes.size());
    int16_t curIdx = nodeIdx;
    while (true)
    {
      const RQTNode& node = nodes[static_cast<size_t>(curIdx)];
      if (node.tb[comp].present)
      {
        return node.tb[comp].cbf;
      }
      if (node.isSplit)
      {
        break;
      }
      assert(comp != COMPONENT_Y && node.parentIdx >= 0);
      curIdx = node.parentIdx;
      assert(curIdx >= 0 && static_cast<size_t>(curIdx) < nodes.size());
    }

    std::array<int16_t, 32> stack{};
    size_t                  sp = 0;
    stack[sp++]                = curIdx;
    while (sp > 0)
    {
      const int16_t  idx = stack[--sp];
      const RQTNode& n   = nodes[static_cast<size_t>(idx)];
      if (n.tb[comp].present)
      {
        if (n.tb[comp].cbf)
        {
          return true;
        }
        continue;
      }
      if (n.isSplit)
      {
        for (int16_t c : n.childIdx)
        {
          if (c >= 0)
          {
            assert(static_cast<size_t>(c) < nodes.size());
            assert(sp < stack.size());
            stack[sp++] = c;
          }
        }
      }
      else
      {
        assert(comp != COMPONENT_Y && n.parentIdx >= 0);
        assert(static_cast<size_t>(n.parentIdx) < nodes.size());
        const RQTNode& parent = nodes[static_cast<size_t>(n.parentIdx)];
        assert(parent.tb[comp].present);
        if (parent.tb[comp].cbf)
        {
          return true;
        }
      }
    }
    return false;
  }
};

struct CodingUnit
{
  uint32_t cuId                = INVALID_CU_ID;
  uint32_t ctuRsAddr           = 0;
  uint32_t sliceStartCtuTsAddr = 0;
  uint32_t tileIdx             = 0;
  Area     lumaArea;
  uint8_t  cuDepth             = 0;
  PartSize partSize            = SIZE_2Nx2N;
  int8_t   qp                  = 0;
  uint8_t  chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);
  uint8_t  numPUs              = 1;
  std::array<PredictionUnit, 4> pus;
  RQTTree  rqt;

  const PredictionUnit& puAtLuma(Position pos) const
  {
    assert(lumaArea.contains(pos));
    if (numPUs == 1)
    {
      return pus[0];
    }
    assert(numPUs == 4 && lumaArea.width == lumaArea.height);
    const uint32_t halfW = lumaArea.width >> 1u;
    const uint32_t halfH = lumaArea.height >> 1u;
    const uint32_t qx    = (pos.x - lumaArea.x >= static_cast<int32_t>(halfW)) ? 1u : 0u;
    const uint32_t qy    = (pos.y - lumaArea.y >= static_cast<int32_t>(halfH)) ? 2u : 0u;
    return pus[qx + qy];
  }

  uint8_t resolvedChromaDir() const
  {
    return (chromaIntraMode == static_cast<uint8_t>(DM_CHROMA_IDX)) ? pus[0].lumaIntraMode : chromaIntraMode;
  }
};

#endif // EDABK_HEVC_COMMONLIB_UNIT_H
