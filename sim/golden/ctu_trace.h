#pragma once

#include "cabac_trace.h"
#include "CommonLib/Rom.h"
#include "CommonLib/UnitTools.h"

// Serialize decisions, not CABAC bins. Tree traversal and spatial neighbours
// belong to the CTU producer. The RTL derives scan positions and context IDs.
inline void traceCtu(CabacSyntaxTrace& out, const PictureCodingStructure& pcs, UInt addr,
                     UInt sliceStart, UInt tile, bool last, bool useSkip, UInt maxSkip, bool hide)
{
  auto neighbourDepth = [&](Position p) -> unsigned {
    if (p.x < 0 || p.y < 0) return 0;
    const CodingUnit* cu = pcs.cuAtLuma(p);
    return cu && areSameSliceAndTile(sliceStart, tile, *cu) ? cu->cuDepth : 0;
  };
  auto split = [&](Position p, unsigned depth, bool flag) {
    out.send((6ull << 60) | depth | (neighbourDepth(Position(p.x-1, p.y)) << 3) |
             (neighbourDepth(Position(p.x, p.y-1)) << 6) | (unsigned(flag) << 9));
  };
  pcs.traverseCtuQuadtree(addr,
    [&](const Area& area, uint8_t depth, bool signaled) {
      if (signaled) split(area.pos(), depth, true);
    },
    [&](const CodingUnit& cu, bool signaled) {
      if (signaled) split(cu.lumaArea.pos(), cu.cuDepth, false);
      if (cu.cuDepth == pcs.log2DiffMaxMinCu())
        out.send((14ull << 60) | unsigned(cu.partSize == SIZE_2Nx2N));
      for (unsigned j = 0; j < cu.numPUs; ++j)
      {
        std::array<int32_t, 3> mpm{};
        deriveIntraLumaMPM(pcs, cu.pus[j].lumaArea.pos(), sliceStart, tile, &cu, mpm);
        out.send((7ull << 60) | cu.pus[j].lumaIntraMode | (mpm[0] << 6) | (mpm[1] << 12) |
                 (mpm[2] << 18) | (unsigned(j+1 == cu.numPUs) << 24));
      }
      out.send((8ull << 60) | cu.chromaIntraMode | (cu.pus[0].lumaIntraMode << 6));
      auto visit = [&](auto&& self, int id) -> void {
        const auto& node = cu.rqt.nodes[id];
        unsigned flags = (g_aucConvertToBit[node.lumaArea.width]+2u) | (node.trDepth << 3) |
                         (node.splitSignaled << 6) | (node.isSplit << 7) | (node.tb[COMPONENT_Y].cbf << 12);
        for (ComponentID comp : {COMPONENT_Cb, COMPONENT_Cr})
        {
          if (node.parentIdx < 0 || cu.rqt.effectiveCbf(node.parentIdx, comp)) flags |= 1u << (7+comp);
          if (cu.rqt.effectiveCbf(id, comp)) flags |= 1u << (9+comp);
        }
        out.send((9ull << 60) | flags);
        if (node.isSplit)
          for (int child : node.childIdx) self(self, child);
        for (ComponentID comp : {COMPONENT_Y, COMPONENT_Cb, COMPONENT_Cr})
        {
          const auto& slot = node.tb[comp];
          if (!slot.present || !slot.cbf) continue;
          const auto coeff = pcs.tbCoeffs(comp, slot);
          const unsigned mode = comp == COMPONENT_Y ? cu.puAtLuma(node.lumaArea.pos()).lumaIntraMode
                                                     : cu.resolvedChromaDir();
          const unsigned logSize = g_aucConvertToBit[coeff.width] + 2u;
          out.send((10ull << 60) | logSize | ((comp != COMPONENT_Y) << 3) | (mode << 4) |
                   ((useSkip && logSize <= maxSkip) << 10) | (slot.transformSkip << 11) | (hide << 12));
          for (unsigned y = 0; y < coeff.height; ++y)
            for (unsigned x = 0; x < coeff.width; ++x)
              out.send((11ull << 60) | static_cast<uint16_t>(coeff.buf[y*coeff.stride+x]));
        }
      };
      visit(visit, 0);
    });
  if (!last) out.send(3u << 13);
}

inline void traceSao(CabacSyntaxTrace& out, const SAOBlkParam& block, const Bool* enabled,
                     bool left, bool above, bool onlyMerge)
{
  const auto& y = block[COMPONENT_Y];
  const bool mergeLeft = left && y.modeIdc == SAO_MODE_MERGE && y.typeIdc == SAO_MERGE_LEFT;
  const bool mergeAbove = above && y.modeIdc == SAO_MODE_MERGE && y.typeIdc == SAO_MERGE_ABOVE;
  out.send((12ull << 60) | left | (above << 1) | (mergeLeft << 2) | (mergeAbove << 3));
  if (mergeLeft || mergeAbove || onlyMerge) return;
  for (int c = 0; c < MAX_NUM_COMPONENT; ++c)
  {
    if (!enabled[c]) continue;
    const auto& p = block[c];
    const bool bo = p.typeIdc == SAO_TYPE_BO;
    unsigned fields = (c == COMPONENT_Cr) << 2;
    if (p.modeIdc == SAO_MODE_NEW)
    {
      fields |= (bo ? 1 : 2) | ((bo ? p.typeAuxInfo : p.typeIdc - SAO_TYPE_START_EO) << 3);
      for (int i = 0; i < 4; ++i)
      {
        const int idx = bo ? (p.typeAuxInfo+i)%32 : i+(i>=SAO_CLASS_EO_PLAIN);
        fields |= (p.offset[idx] & 15u) << (8+4*i);
      }
    }
    out.send((13ull << 60) | fields);
  }
}
