/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "FlatEncCu.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"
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

namespace
{

template <typename LeafT>
void populateMetaCuFromLeaf(CodingUnit& dst, const PictureCodingStructure& pcs, uint32_t ctuRsAddr,
                            const LeafT& leaf)
{
  dst.cuId                = pcs.computeCuId(ctuRsAddr, leaf.lumaArea.pos());
  dst.ctuRsAddr           = leaf.ctuRsAddr;
  dst.sliceStartCtuTsAddr = leaf.sliceStartCtuTsAddr;
  dst.tileIdx             = leaf.tileIdx;
  dst.lumaArea            = leaf.lumaArea;
  dst.cuDepth             = leaf.cuDepth;
  dst.partSize            = leaf.partSize;
  dst.qp                  = leaf.qp;
  dst.chromaIntraMode     = leaf.chromaIntraMode;
  dst.numPUs              = leaf.numPUs;
  dst.pus                 = leaf.pus;
  dst.rqt.nodes.clear();
}

uint32_t countActiveTbBins(const Slice&              slice,
                           const CodingUnit&         leafCu,
                           const Area&               tuLumaArea,
                           ComponentID               comp,
                           const TransformBlockSlot& slot,
                           const TCoeff*             coeffBuf,
                           TUEntropyCodingParameters& outParams)
{
  const UInt mode = isLuma(comp) ? leafCu.puAtLuma(tuLumaArea.pos()).lumaIntraMode
                                 : leafCu.resolvedChromaDir();
  getTUEntropyCodingParameters(outParams, slot.tbSize.width, slot.tbSize.height, comp,
                               deriveIntraScanType(slot.tbSize.width, comp, static_cast<Int>(mode)),
                               slice.sps.transformSkipContext && slot.transformSkip);
  const bool tsEligible = slice.pps.useTransformSkip &&
                          (slot.tbSize.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
  const uint32_t tsBins = tsEligible ? 1u : 0u;
  return tsBins + StaticRateEstimator::countCoeffLevelsBins(coeffBuf,
                                                            slot.tbSize.width,
                                                            slot.tbSize.height,
                                                            comp,
                                                            slice,
                                                            outParams,
                                                            slice.pps.signDataHidingEnabled);
}

uint32_t truncateTuCoeffsToBudget(TCoeff*                          coeffBuf,
                                  UInt                             width,
                                  UInt                             height,
                                  ComponentID                      comp,
                                  const Slice&                     slice,
                                  const TUEntropyCodingParameters& codingParams,
                                  bool                             tsEligible,
                                  uint32_t                         tuBudget,
                                  TCoeff*                          workCoeff,
                                  TCoeff*                          bestCoeff,
                                  bool&                            outNonZero)
{
  const UInt totalCoeffs = width * height;
  const bool sdhEnabled  = slice.pps.signDataHidingEnabled;
  const uint32_t tsBins  = tsEligible ? 1u : 0u;

  Int lastScanPos = -1;
  for (Int pos = static_cast<Int>(totalCoeffs) - 1; pos >= 0; --pos)
  {
    if (coeffBuf[codingParams.scan[pos]] != 0)
    {
      lastScanPos = pos;
      break;
    }
  }

  if (lastScanPos < 0 || tuBudget <= tsBins)
  {
    std::memset(coeffBuf, 0, sizeof(TCoeff) * totalCoeffs);
    outNonZero = false;
    return 0u;
  }

  uint32_t bestBins = 0u;
  bool     bestNz   = false;

  Int lo = 1;
  Int hi = lastScanPos + 1;
  while (lo <= hi)
  {
    const Int mid = lo + ((hi - lo) >> 1);
    std::memcpy(workCoeff, coeffBuf, sizeof(TCoeff) * totalCoeffs);
    for (Int pos = mid; pos <= lastScanPos; ++pos)
    {
      workCoeff[codingParams.scan[pos]] = 0;
    }

    TCoeff absSum = 0;
    if (sdhEnabled)
    {
      absSum = repairSdhParityMonotonic(workCoeff, width, height, codingParams);
    }
    else
    {
      for (UInt i = 0u; i < totalCoeffs; ++i)
      {
        const TCoeff v = workCoeff[i];
        absSum += (v < 0) ? -v : v;
      }
    }

    const uint32_t bins = (absSum > 0)
                            ? (tsBins + StaticRateEstimator::countCoeffLevelsBins(
                                          workCoeff, width, height, comp, slice, codingParams, sdhEnabled))
                            : 0u;
    if (bins <= tuBudget)
    {
      bestBins = bins;
      bestNz   = (absSum > 0);
      if (bestNz)
      {
        std::memcpy(bestCoeff, workCoeff, sizeof(TCoeff) * totalCoeffs);
      }
      lo = mid + 1;
    }
    else
    {
      hi = mid - 1;
    }
  }

  if (bestNz)
  {
    std::memcpy(coeffBuf, bestCoeff, sizeof(TCoeff) * totalCoeffs);
    outNonZero = true;
    return bestBins;
  }

  std::memset(coeffBuf, 0, sizeof(TCoeff) * totalCoeffs);
  outNonZero = false;
  return 0u;
}

} // namespace

uint32_t FlatEncCu::countIntraCtuBinsUpperBound(const Slice&        slice,
                                                ChromaFormat        chromaFmt,
                                                const Position&     ctuOrig,
                                                const CuStackFrame& rootFrame,
                                                CoeffView           ctuCoeffs,
                                                uint32_t&           outHeaderBins) const
{
  const UInt maxDiff    = slice.sps.log2DiffMaxMinCodingBlockSize;
  const UInt numComps   = getNumberValidComponents(chromaFmt);
  // 85 is the exact theoretical maximum total CU nodes (1 + 4 + 16 + 64) in a 64x64 CTU.
  uint32_t   headerBins = 85u;
  uint32_t   residBins  = 0u;

  CodingUnit leafCu;
  for (uint16_t i = 0u; i < rootFrame.bestLeafCount; ++i)
  {
    const CuLeaf& leaf = rootFrame.bestLeaves[i];
    headerBins += (leaf.cuDepth == maxDiff) ? 1u : 0u;
    headerBins += 6u * static_cast<uint32_t>(leaf.numPUs);
    headerBins += 3u;

    const RQTNode* nodes = rootFrame.bestRqtPool + leaf.rqtStart;
    headerBins += StaticRateEstimator::countTransformTreeHeaderBins(nodes, leaf.rqtCount);

    leafCu.lumaArea        = leaf.lumaArea;
    leafCu.cuDepth         = leaf.cuDepth;
    leafCu.partSize        = leaf.partSize;
    leafCu.qp              = leaf.qp;
    leafCu.chromaIntraMode = leaf.chromaIntraMode;
    leafCu.numPUs          = leaf.numPUs;
    leafCu.pus             = leaf.pus;

    for (uint16_t nIdx = 0u; nIdx < leaf.rqtCount; ++nIdx)
    {
      const RQTNode& node = nodes[nIdx];
      for (UInt c = 0u; c < numComps; ++c)
      {
        const ComponentID         comp = ComponentID(c);
        const TransformBlockSlot& slot = node.tb[c];
        if (!slot.present || !slot.cbf)
        {
          continue;
        }
        const uint32_t relX    = static_cast<uint32_t>(node.lumaArea.x - ctuOrig.x);
        const uint32_t relY    = static_cast<uint32_t>(node.lumaArea.y - ctuOrig.y);
        const uint32_t candOff = zOrderInCtu4x4(relX, relY) * (c == COMPONENT_Y ? 16u : 4u);
        TUEntropyCodingParameters codingParams;
        residBins += countActiveTbBins(slice, leafCu, node.lumaArea, comp, slot,
                                       ctuCoeffs.data(comp) + candOff, codingParams);
      }
    }
  }

  outHeaderBins = headerBins;
  return headerBins + residBins;
}

void FlatEncCu::buildMinimalZeroFallbackCtu(Picture&      pic,
                                            UInt          ctuRsAddr,
                                            const Slice&  slice,
                                            CuStackFrame& rootFrame)
{
  const Position     ctuOrig   = pic.pcs.ctuOrigin(ctuRsAddr);
  const Area&        ctuArea   = rootFrame.cuArea;
  const uint32_t     picWidth  = static_cast<uint32_t>(pic.picWidth);
  const uint32_t     picHeight = static_cast<uint32_t>(pic.picHeight);
  const UInt         maxDiff   = slice.sps.log2DiffMaxMinCodingBlockSize;
  const UInt         numComps  = getNumberValidComponents(pic.chromaFormat);

  pic.pcs.clearRegion(ctuRsAddr, ctuArea);
  std::memset(m_bestCoeff[0].y, 0, sizeof(TCoeff) * (MAX_CU_SIZE * MAX_CU_SIZE));
  std::memset(m_bestCoeff[0].cb, 0, sizeof(TCoeff) * ((MAX_CU_SIZE >> 1) * (MAX_CU_SIZE >> 1)));
  std::memset(m_bestCoeff[0].cr, 0, sizeof(TCoeff) * ((MAX_CU_SIZE >> 1) * (MAX_CU_SIZE >> 1)));

  rootFrame.bestLeafCount = 0u;
  rootFrame.bestRqtCount  = 0u;

  struct SplitItem
  {
    Area     area;
    uint32_t depth;
  };
  std::array<SplitItem, 32> stack{};
  size_t                    sp = 0u;
  stack[sp++]                  = { ctuArea, 0u };

  while (sp > 0u)
  {
    const SplitItem item = stack[--sp];
    if (static_cast<uint32_t>(item.area.x) >= picWidth || static_cast<uint32_t>(item.area.y) >= picHeight)
    {
      continue;
    }

    const bool isBoundary = (static_cast<uint32_t>(item.area.x) + item.area.width > picWidth) ||
                            (static_cast<uint32_t>(item.area.y) + item.area.height > picHeight);
    if (isBoundary && item.depth < maxDiff)
    {
      const UInt hw = item.area.width >> 1;
      const UInt hh = item.area.height >> 1;
      assert(sp + 4u <= stack.size());
      for (int q = 3; q >= 0; --q)
      {
        const Area subArea(item.area.x + static_cast<Int>((q & 1) * hw),
                           item.area.y + static_cast<Int>((q >> 1) * hh),
                           hw,
                           hh);
        stack[sp++] = { subArea, item.depth + 1u };
      }
      continue;
    }

    assert(rootFrame.bestLeafCount < rootFrame.bestLeafCap);
    const uint16_t rqtStart = rootFrame.bestRqtCount;
    const uint16_t rqtCap   = static_cast<uint16_t>(rootFrame.bestRqtCap - rqtStart);
    const uint16_t rqtCount = IntraRdoSearch::buildMinimalZeroRqt(
      item.area, slice.sps.quadtreeTULog2MaxSize, rootFrame.bestRqtPool + rqtStart, rqtCap);
    rootFrame.bestRqtCount = static_cast<uint16_t>(rqtStart + rqtCount);

    CuLeaf& leaf             = rootFrame.bestLeaves[rootFrame.bestLeafCount++];
    leaf.ctuRsAddr           = ctuRsAddr;
    leaf.sliceStartCtuTsAddr = slice.sliceCurStartCtuTsAddr;
    leaf.tileIdx             = pic.tileIdxMap[ctuRsAddr];
    leaf.lumaArea            = item.area;
    leaf.cuDepth             = static_cast<uint8_t>(item.depth);
    leaf.partSize            = SIZE_2Nx2N;
    leaf.qp                  = static_cast<int8_t>(slice.sliceQp);
    leaf.chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);
    leaf.numPUs              = 1u;
    leaf.pus[0].lumaArea     = item.area;
    leaf.pus[0].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
    leaf.rqtStart            = rqtStart;
    leaf.rqtCount            = rqtCount;

    populateMetaCuFromLeaf(m_metaCu, pic.pcs, ctuRsAddr, leaf);

    const RQTNode* nodes = rootFrame.bestRqtPool + rqtStart;
    for (UInt c = 0u; c < numComps; ++c)
    {
      const ComponentID comp = ComponentID(c);
      for (uint16_t nIdx = 0u; nIdx < rqtCount; ++nIdx)
      {
        const TransformBlockSlot& slot = nodes[nIdx].tb[c];
        if (!slot.present)
        {
          continue;
        }
        m_rdo.reconstructTuFromCoeffs(pic, slice, m_metaCu, nodes[nIdx].lumaArea, comp, slot,
                                      nullptr, m_bestRec[0], ctuOrig);
      }
    }
    pic.pcs.publishCuLeaf(m_metaCu);
  }
}

void FlatEncCu::enforceCtuBinBudget(Picture&      pic,
                                    UInt          ctuRsAddr,
                                    const Slice&  slice,
                                    CuStackFrame& rootFrame)
{
  const Position ctuOrig    = pic.pcs.ctuOrigin(ctuRsAddr);
  uint32_t       headerBins = 0u;
  uint32_t       estBins    = countIntraCtuBinsUpperBound(slice, pic.chromaFormat, ctuOrig, rootFrame,
                                                          m_bestCoeff[0], headerBins);
  if (estBins <= m_maxIntraBinsPerCtu)
  {
    return;
  }

  // Tier 2: Causal high-frequency truncation + monotonic SDH repair + inverseBlock re-reconstruction.
  if (headerBins >= m_maxIntraBinsPerCtu)
  {
    buildMinimalZeroFallbackCtu(pic, ctuRsAddr, slice, rootFrame);
    return;
  }

  const UInt     numComps              = getNumberValidComponents(pic.chromaFormat);
  const uint64_t availResidualBins     = static_cast<uint64_t>(m_maxIntraBinsPerCtu - headerBins);
  uint32_t       remainingResidualBins = static_cast<uint32_t>(availResidualBins);
  uint32_t       carriedSurplus        = 0u;
  bool           anyActiveTb           = false;
  for (uint16_t i = 0u; i < rootFrame.bestLeafCount && !anyActiveTb; ++i)
  {
    const CuLeaf&  leaf  = rootFrame.bestLeaves[i];
    const RQTNode* nodes = rootFrame.bestRqtPool + leaf.rqtStart;
    for (uint16_t nIdx = 0u; nIdx < leaf.rqtCount && !anyActiveTb; ++nIdx)
    {
      for (UInt c = 0u; c < numComps; ++c)
      {
        const TransformBlockSlot& slot = nodes[nIdx].tb[c];
        if (slot.present && slot.cbf)
        {
          anyActiveTb = true;
          break;
        }
      }
    }
  }

  if (!anyActiveTb)
  {
    buildMinimalZeroFallbackCtu(pic, ctuRsAddr, slice, rootFrame);
    return;
  }

  pic.pcs.clearRegion(ctuRsAddr, rootFrame.cuArea);

  struct RqtFrame
  {
    int     nodeIdx;
    uint8_t phase;
  };
  std::array<RqtFrame, 32> rqtStack{};

  for (uint16_t i = 0u; i < rootFrame.bestLeafCount; ++i)
  {
    const CuLeaf& leaf  = rootFrame.bestLeaves[i];
    RQTNode*      nodes = rootFrame.bestRqtPool + leaf.rqtStart;
    populateMetaCuFromLeaf(m_metaCu, pic.pcs, ctuRsAddr, leaf);

    size_t sp      = 0u;
    rqtStack[sp++] = { 0, 0u };
    while (sp > 0u)
    {
      const RqtFrame rf   = rqtStack[--sp];
      RQTNode&       node = nodes[static_cast<size_t>(rf.nodeIdx)];
      if (rf.phase == 0u && node.isSplit)
      {
        assert(sp + 5u <= rqtStack.size());
        rqtStack[sp++] = { rf.nodeIdx, 1u };
        for (int q = 3; q >= 0; --q)
        {
          rqtStack[sp++] = { node.childIdx[static_cast<size_t>(q)], 0u };
        }
        continue;
      }

      for (UInt c = 0u; c < numComps; ++c)
      {
        TransformBlockSlot& slot = node.tb[c];
        if (!slot.present)
        {
          continue;
        }
        const ComponentID comp     = ComponentID(c);
        const uint32_t    relX     = static_cast<uint32_t>(node.lumaArea.x - ctuOrig.x);
        const uint32_t    relY     = static_cast<uint32_t>(node.lumaArea.y - ctuOrig.y);
        const uint32_t    candOff  = zOrderInCtu4x4(relX, relY) * (c == COMPONENT_Y ? 16u : 4u);
        TCoeff* const     coeffPtr = m_bestCoeff[0].data(comp) + candOff;

        if (slot.cbf)
        {
          // Division-free quota over 6,144 max 4:2:0 CTU samples (43,690 * 6,144 <= 2^28) + surplus carry-over.
          const uint64_t tuPels    = slot.tbSize.area();
          const uint32_t baseQuota = static_cast<uint32_t>((availResidualBins * tuPels * 43690ull) >> 28);
          const uint32_t tuBudget  = std::min<uint32_t>(remainingResidualBins, baseQuota + carriedSurplus);

          TUEntropyCodingParameters codingParams;
          uint32_t curBins = countActiveTbBins(slice, m_metaCu, node.lumaArea, comp, slot, coeffPtr, codingParams);
          if (curBins > tuBudget)
          {
            const bool tsEligible = slice.pps.useTransformSkip &&
                                    (slot.tbSize.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
            bool nonZero = false;
            curBins = truncateTuCoeffsToBudget(coeffPtr, slot.tbSize.width, slot.tbSize.height, comp, slice,
                                               codingParams, tsEligible, tuBudget,
                                               m_tier2WorkCoeff.data(), m_tier2BestCoeff.data(), nonZero);
            if (!nonZero)
            {
              slot.cbf           = false;
              slot.transformSkip = false;
            }
          }
          carriedSurplus        = (tuBudget >= curBins) ? (tuBudget - curBins) : 0u;
          remainingResidualBins = (remainingResidualBins >= curBins) ? (remainingResidualBins - curBins) : 0u;
        }

        m_rdo.reconstructTuFromCoeffs(pic, slice, m_metaCu, node.lumaArea, comp, slot,
                                      coeffPtr, m_bestRec[0], ctuOrig);
      }
    }

    pic.pcs.publishCuLeaf(m_metaCu);
  }

  // Tier 3 backstop: guarantee strict compliance even in pathological cases.
  estBins = countIntraCtuBinsUpperBound(slice, pic.chromaFormat, ctuOrig, rootFrame, m_bestCoeff[0], headerBins);
  if (estBins > m_maxIntraBinsPerCtu)
  {
    buildMinimalZeroFallbackCtu(pic, ctuRsAddr, slice, rootFrame);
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

        bool skipCu8NxN = false;
#ifdef EDABK_RMD_RECON_REF
        skipCu8NxN = (m_fastRmdMode == FastRmdMode::Gradient10 &&
                      f.cuArea.width == 8u && f.cuArea.height == 8u &&
                      lx < 64u && ly < 64u) &&
                     m_pre.preAnalysisTable().shouldSkipCu8NxN(lx, ly);
#endif

        if (d == maxDiff && f.cuArea.width > (1u << slice.sps.quadtreeTULog2MinSize) &&
            !skipCuSplitByEdge && !skipCu8NxN && !(m_enableAllZeroEarlyStop && bestAllZero))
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
      enforceCtuBinBudget(pic, ctuRsAddr, slice, f);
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
