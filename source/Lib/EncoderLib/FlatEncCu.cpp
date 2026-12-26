/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "FlatEncCu.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Slice.h"
#include "CommonLib/UnitTools.h"
#include "StaticRateEstimator.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

FlatEncCu::FlatEncCu(TrQuant&               trQuant,
                     const StaticRateTable& rateTable,
                     bool                   enableAllZeroEarlyStop,
                     FastRmdMode            fastRmdMode,
                     FastQuantMode          fastQuantMode)
  : m_rateTable(rateTable)
  , m_enableAllZeroEarlyStop(enableAllZeroEarlyStop)
  , m_fastRmdMode(fastRmdMode)
  , m_rdo(trQuant, rateTable, fastRmdMode, m_ctuOrig, m_pre, m_scratch, fastQuantMode)
{
  m_ctuOrig.lumaWidth = MAX_CU_SIZE;
  static constexpr std::array<uint16_t, kMaxCuDepth> kDepthMaxLeaves   = { 64u, 16u, 4u, 1u };
  static constexpr std::array<uint16_t, kMaxCuDepth> kDepthMaxRqtNodes = { 341u, 85u, 21u, 5u };

  uint32_t lumaOff       = 0u;
  uint32_t chromaOff     = 0u;
  uint16_t bestLeafOff   = 0u;
  uint16_t splitLeafOff  = 0u;
  uint16_t bestRqtOff    = 0u;
  uint16_t splitRqtOff   = 0u;

  for (uint32_t d = 0; d < kMaxCuDepth; ++d)
  {
    const uint32_t w          = static_cast<uint32_t>(MAX_CU_SIZE) >> d;
    const uint32_t lumaPels   = w * w;
    const uint32_t chromaPels = lumaPels >> 2;

    m_bestRec[d] = { m_recStorageA.y.data() + lumaOff,
                     m_recStorageA.cb.data() + chromaOff,
                     m_recStorageA.cr.data() + chromaOff,
                     w };
    m_tempRec[d] = { m_recStorageB.y.data() + lumaOff,
                     m_recStorageB.cb.data() + chromaOff,
                     m_recStorageB.cr.data() + chromaOff,
                     w };

    m_bestCoeff[d] = { m_bestCoeffY.data() + lumaOff,
                       m_bestCoeffCb.data() + chromaOff,
                       m_bestCoeffCr.data() + chromaOff };
    if (d + 1u < kMaxCuDepth)
    {
      m_splitCoeff[d] = { m_splitCoeffY.data() + lumaOff,
                          m_splitCoeffCb.data() + chromaOff,
                          m_splitCoeffCr.data() + chromaOff };
    }
    else
    {
      m_splitCoeff[d] = {};
    }

    CuStackFrame& sf = m_stack[d];
    sf.bestLeafCap   = kDepthMaxLeaves[d];
    sf.bestRqtCap    = kDepthMaxRqtNodes[d];
    sf.bestLeaves    = m_bestLeavesStorage.data() + bestLeafOff;
    sf.bestRqtPool   = m_bestRqtStorage.data() + bestRqtOff;
    bestLeafOff      = static_cast<uint16_t>(bestLeafOff + sf.bestLeafCap);
    bestRqtOff       = static_cast<uint16_t>(bestRqtOff + sf.bestRqtCap);

    if (d + 1u < kMaxCuDepth)
    {
      sf.splitLeafCap = kDepthMaxLeaves[d];
      sf.splitRqtCap  = kDepthMaxRqtNodes[d];
      sf.splitLeaves  = m_splitLeavesStorage.data() + splitLeafOff;
      sf.splitRqtPool = m_splitRqtStorage.data() + splitRqtOff;
      splitLeafOff    = static_cast<uint16_t>(splitLeafOff + sf.splitLeafCap);
      splitRqtOff     = static_cast<uint16_t>(splitRqtOff + sf.splitRqtCap);
    }

    lumaOff   += lumaPels;
    chromaOff += chromaPels;
  }
  assert(lumaOff == kPackedLumaPelsAll && chromaOff == kPackedChromaPelsAll);
  assert(bestLeafOff == kPackedBestLeaves && splitLeafOff == kPackedSplitLeaves);
  assert(bestRqtOff == kPackedBestRqtNodes && splitRqtOff == kPackedSplitRqtNodes);
  m_publishCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
}

void FlatEncCu::loadCtuOrigFromOrgFrame(ChromaFormat                                  chromaFmt,
                                        const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                                        const Area&                                   clippedCtu)
{
  const UInt numComps = getNumberValidComponents(chromaFmt);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const Area        compArea = lumaToComponent420(clippedCtu, comp);
    PelBuf            dst      = m_ctuOrig.planeBuf(comp);
    const CPelBuf&    src      = orgFrame[c];
    const UInt        cw       = compArea.width;
    const UInt        ch       = compArea.height;

    if (src.buf == nullptr || src.width == 0u || src.height == 0u)
    {
      for (UInt ly = 0; ly < ch; ++ly)
      {
        std::memset(dst.row(ly), 0, static_cast<size_t>(cw) * sizeof(Pel));
      }
      continue;
    }

    const UInt srcX0 = static_cast<UInt>(compArea.x);
    const UInt srcY0 = static_cast<UInt>(compArea.y);
    for (UInt ly = 0; ly < ch; ++ly)
    {
      const UInt sy     = std::min<UInt>(srcY0 + ly, src.height - 1u);
      const Pel* srcRow = src.row(sy);
      Pel*       dstRow = dst.row(ly);
      const UInt copyW  = (srcX0 < src.width) ? std::min<UInt>(cw, src.width - srcX0) : 0u;
      if (copyW > 0u)
      {
        std::memcpy(dstRow, srcRow + srcX0, static_cast<size_t>(copyW) * sizeof(Pel));
      }
      const Pel padPel = srcRow[src.width - 1u];
      for (UInt lx = copyW; lx < cw; ++lx)
      {
        dstRow[lx] = padPel;
      }
    }
  }
}

void FlatEncCu::addSplitFlagFracBits(const Picture& pic,
                                      const Slice&   slice,
                                      UInt           ctuRsAddr,
                                      const Area&    cuArea,
                                      uint32_t       depth,
                                      bool           splitFlag,
                                      uint64_t&      totalFracBits)
{
  const UInt maxDiff = slice.sps.log2DiffMaxMinCodingBlockSize;
  if (depth < maxDiff)
  {
    const UInt ctx = querySplitFlagContext(pic.pcs,
                                           cuArea.pos(),
                                           static_cast<uint8_t>(depth),
                                           slice.sliceCurStartCtuTsAddr,
                                           pic.tileIdxMap[ctuRsAddr]);
    totalFracBits += StaticRateEstimator::estimateSplitFlagFracBits(m_rateTable, splitFlag, ctx);
  }
}

void FlatEncCu::checkIntraMode(Picture&      pic,
                                const Slice&  slice,
                                UInt          ctuRsAddr,
                                uint32_t      depth,
                                PartSize      partSize,
                                CuStackFrame& frame,
                                bool&         outAllZero)
{
  const Area& cuArea = frame.cuArea;

  const auto     trial     = m_rdo.evaluate(pic, slice, ctuRsAddr, cuArea, depth, partSize, m_tempRec[depth]);
  const auto&    cu        = trial.cu;
  const uint64_t totalCost = FixedPointRdCost::calcRdCostFracBitsQ16(trial.fracBits, trial.dist, cu.qp);

  if (totalCost < frame.bestCost)
  {
    frame.bestCost     = totalCost;
    frame.bestFracBits = trial.fracBits;
    frame.bestDist     = trial.dist;
    std::swap(m_bestRec[depth], m_tempRec[depth]);

    const size_t lumaSamples   = cuArea.size().area();
    const size_t chromaSamples = lumaToChroma420(cuArea.size()).area();
    std::memcpy(m_bestCoeff[depth].y, trial.coeffs.y.data(), lumaSamples * sizeof(TCoeff));
    std::memcpy(m_bestCoeff[depth].cb, trial.coeffs.cb.data(), chromaSamples * sizeof(TCoeff));
    std::memcpy(m_bestCoeff[depth].cr, trial.coeffs.cr.data(), chromaSamples * sizeof(TCoeff));

    const uint16_t numRqtNodes = static_cast<uint16_t>(cu.rqt.nodes.size());
    assert(numRqtNodes <= frame.bestRqtCap);
    for (uint16_t i = 0; i < numRqtNodes; ++i)
    {
      frame.bestRqtPool[i] = cu.rqt.nodes[i];
    }
    frame.bestRqtCount = numRqtNodes;

    CuLeaf& leaf             = frame.bestLeaves[0];
    leaf.ctuRsAddr           = cu.ctuRsAddr;
    leaf.sliceStartCtuTsAddr = cu.sliceStartCtuTsAddr;
    leaf.tileIdx             = cu.tileIdx;
    leaf.lumaArea            = cu.lumaArea;
    leaf.cuDepth             = cu.cuDepth;
    leaf.partSize            = cu.partSize;
    leaf.qp                  = cu.qp;
    leaf.chromaIntraMode     = cu.chromaIntraMode;
    leaf.numPUs              = cu.numPUs;
    leaf.pus                 = cu.pus;
    leaf.rqtStart            = 0;
    leaf.rqtCount            = numRqtNodes;
    frame.bestLeafCount      = 1u;

    bool allZero = true;
    for (uint16_t i = 0; i < numRqtNodes && allZero; ++i)
    {
      const RQTNode& n = cu.rqt.nodes[i];
      for (uint32_t c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        if (n.tb[c].present && n.tb[c].cbf)
        {
          allZero = false;
          break;
        }
      }
    }
    outAllZero = allZero;
  }
}

void FlatEncCu::publishLeavesMetadataToPcs(Picture&            pic,
                                            uint32_t            ctuRsAddr,
                                            const Area&         regionArea,
                                            const CuStackFrame& frame)
{
  PictureCodingStructure& pcs = pic.pcs;
  pcs.clearRegion(ctuRsAddr, regionArea);

  for (uint16_t i = 0; i < frame.bestLeafCount; ++i)
  {
    const CuLeaf& leaf        = frame.bestLeaves[i];
    m_metaCu.cuId             = pcs.computeCuId(ctuRsAddr, leaf.lumaArea.pos());
    m_metaCu.ctuRsAddr        = leaf.ctuRsAddr;
    m_metaCu.sliceStartCtuTsAddr = leaf.sliceStartCtuTsAddr;
    m_metaCu.tileIdx          = leaf.tileIdx;
    m_metaCu.lumaArea         = leaf.lumaArea;
    m_metaCu.cuDepth          = leaf.cuDepth;
    m_metaCu.partSize         = leaf.partSize;
    m_metaCu.qp               = leaf.qp;
    m_metaCu.chromaIntraMode  = leaf.chromaIntraMode;
    m_metaCu.numPUs           = leaf.numPUs;
    m_metaCu.pus              = leaf.pus;
    m_metaCu.rqt.nodes.clear();
    pcs.publishCuLeaf(m_metaCu);
  }
}

void FlatEncCu::publishFinalCtuToPcs(Picture&            pic,
                                      uint32_t            ctuRsAddr,
                                      const Area&         ctuArea,
                                      const CuStackFrame& rootFrame,
                                      CoeffView           ctuCoeffs)
{
  PictureCodingStructure& pcs     = pic.pcs;
  const Position          ctuOrig = pcs.ctuOrigin(ctuRsAddr);
  pcs.clearRegion(ctuRsAddr, ctuArea);

  for (uint16_t i = 0; i < rootFrame.bestLeafCount; ++i)
  {
    const CuLeaf& leaf           = rootFrame.bestLeaves[i];
    m_publishCu.cuId             = pcs.computeCuId(ctuRsAddr, leaf.lumaArea.pos());
    m_publishCu.ctuRsAddr        = leaf.ctuRsAddr;
    m_publishCu.sliceStartCtuTsAddr = leaf.sliceStartCtuTsAddr;
    m_publishCu.tileIdx          = leaf.tileIdx;
    m_publishCu.lumaArea         = leaf.lumaArea;
    m_publishCu.cuDepth          = leaf.cuDepth;
    m_publishCu.partSize         = leaf.partSize;
    m_publishCu.qp               = leaf.qp;
    m_publishCu.chromaIntraMode  = leaf.chromaIntraMode;
    m_publishCu.numPUs           = leaf.numPUs;
    m_publishCu.pus              = leaf.pus;

    m_publishCu.rqt.nodes.resize(leaf.rqtCount);
    for (uint16_t nIdx = 0; nIdx < leaf.rqtCount; ++nIdx)
    {
      RQTNode node = rootFrame.bestRqtPool[leaf.rqtStart + nIdx];
      for (uint32_t c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        TransformBlockSlot& slot = node.tb[c];
        if (!slot.present)
        {
          continue;
        }
        const ComponentID comp   = ComponentID(c);
        const uint32_t    relX   = static_cast<uint32_t>(node.lumaArea.x - ctuOrig.x);
        const uint32_t    relY   = static_cast<uint32_t>(node.lumaArea.y - ctuOrig.y);
        const uint32_t    candOff = zOrderInCtu4x4(relX, relY) * (c == COMPONENT_Y ? 16u : 4u);
        const CCoeffBuf   srcView(ctuCoeffs.data(comp) + candOff, static_cast<ptrdiff_t>(slot.tbSize.width), slot.tbSize);
        slot.coeffOffset = pcs.computeCoeffOffset(ctuRsAddr, node.lumaArea.pos(), comp);
        pcs.tbCoeffsMutable(comp, slot).copyFrom(srcView);
      }
      m_publishCu.rqt.nodes[nIdx] = node;
    }

    pcs.publishCuLeaf(m_publishCu);
  }
}

void FlatEncCu::compressCtuStreaming(Picture&                                      pic,
                                     UInt                                          ctuRsAddr,
                                     const Slice&                                  slice,
                                     const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                                     const IntraStreamRefs&                        refs)
{
  const Position ctuOrig = pic.pcs.ctuOrigin(ctuRsAddr);
  const Area     ctuArea(ctuOrig.x, ctuOrig.y, slice.sps.ctuWidth, slice.sps.ctuHeight);
  const Area     clipped = ctuArea.clipTo(static_cast<uint32_t>(pic.picWidth), static_cast<uint32_t>(pic.picHeight));

  pic.pcs.clearRegion(ctuRsAddr, ctuArea);
  if (!clipped.empty())
  {
    loadCtuOrigFromOrgFrame(pic.chromaFormat, orgFrame, clipped);
  }
  m_rdo.loadStreamCanvasRefs(pic, ctuOrig, refs);
  compressCtuCore(pic, ctuRsAddr, slice);
}

void FlatEncCu::compressCtuCore(Picture& pic, UInt ctuRsAddr, const Slice& slice)
{
  EDABK_BENCH_BEGIN_CTU_TILE(pic.tileIdxMap[ctuRsAddr]);
  const Position ctuOrig   = pic.pcs.ctuOrigin(ctuRsAddr);
  const uint32_t picWidth  = static_cast<uint32_t>(pic.picWidth);
  const uint32_t picHeight = static_cast<uint32_t>(pic.picHeight);
  const UInt     maxDiff   = slice.sps.log2DiffMaxMinCodingBlockSize;

  {
    CuStackFrame& root   = m_stack[0];
    root.cuArea          = Area(ctuOrig.x, ctuOrig.y, slice.sps.ctuWidth, slice.sps.ctuHeight);
    root.entered         = false;
    root.partIdxInParent = 0;
    const Area    clipped = root.cuArea.clipTo(picWidth, picHeight);
    const CPelBuf orgY    = m_ctuOrig.planeBuf(COMPONENT_Y);
    if (m_fastRmdMode == FastRmdMode::Gradient10)
    {
      IntraPreAnalysis::CtuPreAnalysisCfg preCfg{};
      preCfg.ctuWidth                = slice.sps.ctuWidth;
      preCfg.ctuHeight               = slice.sps.ctuHeight;
      preCfg.clipW                   = clipped.width;
      preCfg.clipH                   = clipped.height;
      preCfg.maxDiff                 = maxDiff;
      preCfg.quadtreeTULog2MinSize   = slice.sps.quadtreeTULog2MinSize;
      preCfg.bitDepth                = slice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
      preCfg.chromaFormat            = pic.chromaFormat;
      preCfg.qp                      = slice.sliceQp;
      preCfg.intraSmoothingDisabled  = slice.sps.intraSmoothingDisabled;
      preCfg.useStrongIntraSmoothing = slice.sps.useStrongIntraSmoothing;
      m_pre.runCtuPreAnalysis(preCfg, orgY.buf, orgY.stride, m_scratch);
    }
    else
    {
      m_pre.prepareEdges(orgY.buf, orgY.stride, clipped.width, clipped.height);
    }
  }

  int sp = 0;
  while (sp >= 0)
  {
    const uint32_t d = static_cast<uint32_t>(sp);
    CuStackFrame&  f = m_stack[d];

    if (!f.entered)
    {
      f.entered        = true;
      f.isBoundary     = (static_cast<uint32_t>(f.cuArea.x) + f.cuArea.width > picWidth) ||
                         (static_cast<uint32_t>(f.cuArea.y) + f.cuArea.height > picHeight);
      f.canSplit       = false;
      f.splitAborted   = false;
      f.parentAllZero  = false;
      f.nextChildIdx   = 0;
      f.bestCost       = FixedPointRdCost::kMaxCost;
      f.bestFracBits   = 0;
      f.bestDist       = 0;
      f.bestLeafCount  = 0;
      f.bestRqtCount   = 0;
      f.splitFracBits  = 0;
      f.splitDist      = 0;
      f.splitLeafCount = 0;
      f.splitRqtCount  = 0;

      bool skipCuSplitByEdge = false;
      if (!f.isBoundary)
      {
        const uint32_t lx = static_cast<uint32_t>(f.cuArea.x - ctuOrig.x);
        const uint32_t ly = static_cast<uint32_t>(f.cuArea.y - ctuOrig.y);
        if (m_fastRmdMode == FastRmdMode::Gradient10 && f.cuArea.width >= 8u)
        {
          const auto slot   = IntraPreAnalysis::CtuPreAnalysisTable::puSlotIndex(lx, ly, f.cuArea.width);
          skipCuSplitByEdge = m_pre.preAnalysisTable().skipCuSplitByEdge[slot] != 0u;
        }
        else
        {
          skipCuSplitByEdge = m_pre.shouldSkipCuSplitByEdgeLocal(lx, ly, f.cuArea.width, d, slice.sliceQp);
        }
        bool bestAllZero = false;
        checkIntraMode(pic, slice, ctuRsAddr, d, SIZE_2Nx2N, f, bestAllZero);

        if (d == maxDiff && f.cuArea.width > (1u << slice.sps.quadtreeTULog2MinSize) &&
            !skipCuSplitByEdge && !(m_enableAllZeroEarlyStop && bestAllZero))
        {
          checkIntraMode(pic, slice, ctuRsAddr, d, SIZE_NxN, f, bestAllZero);
        }

        if (f.bestCost != FixedPointRdCost::kMaxCost)
        {
          addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, false, f.bestFracBits);
          f.bestCost      = FixedPointRdCost::calcRdCostFracBitsQ16(f.bestFracBits, f.bestDist, slice.sliceQp);
          f.parentAllZero = bestAllZero;
        }
      }

      f.canSplit = (d < maxDiff) &&
                   (f.isBoundary || (!skipCuSplitByEdge && !(m_enableAllZeroEarlyStop && f.parentAllZero)));
    }

    if (f.canSplit && !f.splitAborted && f.nextChildIdx < 4u)
    {
      const uint32_t partIdx = f.nextChildIdx++;
      const UInt     hw      = f.cuArea.width >> 1;
      const UInt     hh      = f.cuArea.height >> 1;
      const Area     subArea(f.cuArea.x + static_cast<Int>((partIdx & 1u) * hw),
                             f.cuArea.y + static_cast<Int>((partIdx >> 1u) * hh),
                             hw,
                             hh);
      if (static_cast<uint32_t>(subArea.x) < picWidth && static_cast<uint32_t>(subArea.y) < picHeight)
      {
        const uint32_t nextDepth = d + 1u;

        CuStackFrame& child   = m_stack[nextDepth];
        child.cuArea          = subArea;
        child.entered         = false;
        child.partIdxInParent = static_cast<uint8_t>(partIdx);
        ++sp;
        continue;
      }
      continue;
    }

    bool splitWon = false;
    if (f.canSplit && !f.splitAborted)
    {
      if (!f.isBoundary)
      {
        addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, true, f.splitFracBits);
      }
      const uint64_t splitCost = FixedPointRdCost::calcRdCostFracBitsQ16(f.splitFracBits, f.splitDist, slice.sliceQp);

      if (splitCost < f.bestCost)
      {
        splitWon       = true;
        f.bestCost     = splitCost;
        f.bestFracBits = f.splitFracBits;
        f.bestDist     = f.splitDist;
        std::swap(m_bestRec[d], m_tempRec[d]);
        std::swap(m_bestCoeff[d], m_splitCoeff[d]);

        assert(f.splitLeafCount <= f.bestLeafCap && f.splitRqtCount <= f.bestRqtCap);
        f.bestLeafCount = f.splitLeafCount;
        for (uint16_t i = 0; i < f.splitLeafCount; ++i)
        {
          f.bestLeaves[i] = f.splitLeaves[i];
        }
        f.bestRqtCount = f.splitRqtCount;
        for (uint16_t i = 0; i < f.splitRqtCount; ++i)
        {
          f.bestRqtPool[i] = f.splitRqtPool[i];
        }
      }
    }

    {
      const Area clipped = f.cuArea.clipTo(picWidth, picHeight);
      if (!clipped.empty())
      {
        const Area localArea(0, 0, clipped.width, clipped.height);
        const UInt numComps = getNumberValidComponents(pic.chromaFormat);
        for (UInt c = 0; c < numComps; ++c)
        {
          const ComponentID comp = ComponentID(c);
          m_rdo.targetRecSubBuf(pic, comp, lumaToComponent420(clipped, comp)).copyFrom(m_bestRec[d].subPlaneBuf(comp, localArea));
        }
      }
    }

    if (d == 0u)
    {
      publishFinalCtuToPcs(pic, ctuRsAddr, f.cuArea, f, m_bestCoeff[0]);
    }
    else
    {
      if (!splitWon)
      {
        publishLeavesMetadataToPcs(pic, ctuRsAddr, f.cuArea, f);
      }

      CuStackFrame&  p       = m_stack[d - 1u];
      const uint32_t partIdx = f.partIdxInParent;

      const uint16_t rqtBase = p.splitRqtCount;
      assert(rqtBase + f.bestRqtCount <= p.splitRqtCap);
      for (uint16_t i = 0; i < f.bestRqtCount; ++i)
      {
        p.splitRqtPool[rqtBase + i] = f.bestRqtPool[i];
      }
      p.splitRqtCount = static_cast<uint16_t>(rqtBase + f.bestRqtCount);

      assert(p.splitLeafCount + f.bestLeafCount <= p.splitLeafCap);
      for (uint16_t i = 0; i < f.bestLeafCount; ++i)
      {
        CuLeaf leaf      = f.bestLeaves[i];
        leaf.rqtStart    = static_cast<uint16_t>(leaf.rqtStart + rqtBase);
        p.splitLeaves[p.splitLeafCount++] = leaf;
      }

      const size_t qLumaPels   = f.cuArea.size().area();
      const size_t qChromaPels = lumaToChroma420(f.cuArea.size()).area();
      std::memcpy(m_splitCoeff[d - 1u].y + partIdx * qLumaPels,
                  m_bestCoeff[d].y, qLumaPels * sizeof(TCoeff));
      std::memcpy(m_splitCoeff[d - 1u].cb + partIdx * qChromaPels,
                  m_bestCoeff[d].cb, qChromaPels * sizeof(TCoeff));
      std::memcpy(m_splitCoeff[d - 1u].cr + partIdx * qChromaPels,
                  m_bestCoeff[d].cr, qChromaPels * sizeof(TCoeff));

      const UInt hw = f.cuArea.width;
      const UInt hh = f.cuArea.height;
      const Area dstLumaArea(static_cast<Int>((partIdx & 1u) * hw), static_cast<Int>((partIdx >> 1u) * hh), hw, hh);
      for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        const ComponentID comp = ComponentID(c);
        m_tempRec[d - 1u].subPlaneBuf(comp, dstLumaArea).copyFrom(m_bestRec[d].planeBuf(comp));
      }

      p.splitFracBits += f.bestFracBits;
      p.splitDist     += f.bestDist;

      if (!p.isBoundary && p.bestCost != FixedPointRdCost::kMaxCost &&
          FixedPointRdCost::calcRdCostFracBitsQ16(p.splitFracBits, p.splitDist, slice.sliceQp) >= p.bestCost)
      {
        p.splitAborted = true;
      }
    }

    --sp;
  }

#ifdef EDABK_ENABLE_BENCH_COUNTERS
  if (m_fastRmdMode == FastRmdMode::Gradient10)
  {
    m_pre.recordUsage();
  }
#endif
}
