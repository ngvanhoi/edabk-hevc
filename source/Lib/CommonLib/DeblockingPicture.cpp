#include "DeblockingFilter.h"
#include "ChromaFormat.h"
#include "Picture.h"
#include "PictureCodingStructure.h"

#include <array>
#include <cassert>
#include <cstdlib>
#include <vector>

namespace
{
constexpr UInt kDeblockGridLuma = 8;

struct EdgeSegment
{
  UInt x, y;
  DeblockEdgeDir direction;
  ComponentID component;
  UInt strength;
  Int qpP, qpQ;
};

struct DeblockSliceCfg
{
  bool deblockingDisable       = false;
  bool lfAcrossTiles           = true;
  bool lfCrossSliceBoundary    = true;
  Int  betaOffsetDiv2          = 0;
  Int  tcOffsetDiv2            = 0;
  Int  bitDepth[MAX_NUM_CHANNEL_TYPE] = { 8, 8 };
  Int  chromaQpOffset[MAX_NUM_COMPONENT] = { 0, 0, 0 };
};

void filterLeaf(const std::array<PelBuf, MAX_NUM_COMPONENT>& rec,
                ChromaFormat                                 chromaFormat,
                std::vector<EdgeSegment>*                    trace,
                const PictureCodingStructure&                pcs,
                const CodingUnit&                            cu,
                const DeblockSliceCfg&                       cfg,
                DeblockEdgeDir                               direction)
{
  if (cfg.deblockingDisable) return;
  const bool vertical = direction == EDGE_VER;
  std::array<std::array<bool, 16>, 16> boundary{};
  auto mark = [&](const Area& a) {
    const UInt x = (a.x - cu.lumaArea.x) / 4;
    const UInt y = (a.y - cu.lumaArea.y) / 4;
    for (UInt i = 0; i < (vertical ? a.height : a.width) / 4; ++i)
      boundary[vertical ? x : y][(vertical ? y : x) + i] = true;
  };
  for (UInt j = 0; j < cu.numPUs; ++j) mark(cu.pus[j].lumaArea);
  for (const auto& node : cu.rqt.nodes)
    if (!node.isSplit) mark(node.lumaArea);

  for (UInt edge = 0; edge < cu.lumaArea.width; edge += kDeblockGridLuma)
  {
    const UInt line = (vertical ? cu.lumaArea.x : cu.lumaArea.y) + edge;
    if (line == 0) continue;
    for (bool chroma : {false, true})
    {
      if (chroma && (line % (2 * kDeblockGridLuma) != 0)) continue;
      for (UInt pos = 0; pos < cu.lumaArea.width; pos += 4)
      {
        if (!boundary[edge / 4][pos / 4]) continue;
        const UInt x = cu.lumaArea.x + (vertical ? edge : pos);
        const UInt y = cu.lumaArea.y + (vertical ? pos : edge);
        const CodingUnit* p = pcs.cuAtLuma(Position(Int(x) - Int(vertical), Int(y) - Int(!vertical)));
        assert(p);
        if (cu.tileIdx != p->tileIdx && !cfg.lfAcrossTiles) continue;
        if (cu.sliceStartCtuTsAddr != p->sliceStartCtuTsAddr && !cfg.lfCrossSliceBoundary) continue;

        const ComponentID primaryComp = chroma ? COMPONENT_Cb : COMPONENT_Y;
        EdgeSegment seg{x, y, direction, primaryComp, 2u, p->qp, cu.qp};
        if (trace) trace->push_back(seg);
        filterDeblockSegment(rec[primaryComp], chromaFormat, cfg.bitDepth[toChannelType(primaryComp)],
                             cfg.chromaQpOffset[primaryComp], cfg.betaOffsetDiv2, cfg.tcOffsetDiv2,
                             seg.x, seg.y, seg.direction, seg.component,
                             seg.strength, seg.qpP, seg.qpQ, chroma ? 2u : 4u);
        if (chroma)
        {
          seg.component = COMPONENT_Cr;
          if (trace) trace->push_back(seg);
          filterDeblockSegment(rec[COMPONENT_Cr], chromaFormat, cfg.bitDepth[CHANNEL_TYPE_CHROMA],
                               cfg.chromaQpOffset[COMPONENT_Cr], cfg.betaOffsetDiv2, cfg.tcOffsetDiv2,
                               seg.x, seg.y, seg.direction, seg.component,
                               seg.strength, seg.qpP, seg.qpQ, 2u);
        }
      }
    }
  }
}

template <typename CfgForCtu>
void deblockIntraImpl(const std::array<PelBuf, MAX_NUM_COMPONENT>& rec,
                      ChromaFormat                                 chromaFormat,
                      const PictureCodingStructure&                pcs,
                      CfgForCtu&&                                  cfgForCtu)
{
  for (DeblockEdgeDir direction : {EDGE_VER, EDGE_HOR})
  {
    for (UInt addr = 0; addr < pcs.numCtus(); ++addr)
    {
      const DeblockSliceCfg cfg = cfgForCtu(addr);
      pcs.traverseCtuQuadtree(addr, {}, [&](const CodingUnit& cu, bool) {
        filterLeaf(rec, chromaFormat, nullptr, pcs, cu, cfg, direction);
      });
    }
  }
}
} // namespace

void deblockIntraPicture(Picture& pic)
{
  std::array<PelBuf, MAX_NUM_COMPONENT> planes;
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    planes[c] = pic.recBuf(ComponentID(c));
  }

  deblockIntraImpl(planes, pic.chromaFormat, pic.pcs, [&](UInt addr) {
    const Slice& slice = pic.sliceForCtu(addr);
    DeblockSliceCfg cfg;
    cfg.deblockingDisable              = slice.deblockingFilterDisable;
    cfg.lfAcrossTiles                  = slice.pps.loopFilterAcrossTilesEnabled;
    cfg.lfCrossSliceBoundary           = slice.lfCrossSliceBoundaryFlag;
    cfg.betaOffsetDiv2                 = slice.deblockingFilterBetaOffsetDiv2;
    cfg.tcOffsetDiv2                   = slice.deblockingFilterTcOffsetDiv2;
    cfg.bitDepth[CHANNEL_TYPE_LUMA]    = slice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
    cfg.bitDepth[CHANNEL_TYPE_CHROMA]  = slice.sps.bitDepths.recon[CHANNEL_TYPE_CHROMA];
    cfg.chromaQpOffset[COMPONENT_Cb]   = slice.pps.chromaQpOffset[COMPONENT_Cb];
    cfg.chromaQpOffset[COMPONENT_Cr]   = slice.pps.chromaQpOffset[COMPONENT_Cr];
    return cfg;
  });
}
