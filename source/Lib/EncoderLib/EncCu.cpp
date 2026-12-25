#include "EncCu.h"

#include "BinEncoder.h"
#include "CABACWriter.h"
#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Slice.h"
#include "CommonLib/UnitTools.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <utility>
#include <vector>

struct CuSubtree
{
  std::vector<CuCandidate> leaves;
};

namespace
{

void initCandidate(const Picture& pic,
                   const Slice&   slice,
                   UInt           ctuRsAddr,
                   const Area&    cuArea,
                   UInt           depth,
                   PartSize       partSize,
                   CuCandidate&   cand)
{
  cand.cu.cuId                = INVALID_CU_ID;
  cand.cu.ctuRsAddr           = ctuRsAddr;
  cand.cu.sliceStartCtuTsAddr = slice.sliceCurStartCtuTsAddr;
  cand.cu.tileIdx             = pic.tileIdxMap[ctuRsAddr];
  cand.cu.lumaArea            = cuArea;
  cand.cu.cuDepth             = static_cast<uint8_t>(depth);
  cand.cu.partSize            = partSize;
  cand.cu.qp                  = static_cast<int8_t>(slice.sliceQp);
  cand.cu.chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);
  cand.cu.rqt.nodes.clear();

  if (partSize == SIZE_NxN)
  {
    cand.cu.numPUs = 4u;
    const UInt hw  = cuArea.width >> 1;
    const UInt hh  = cuArea.height >> 1;
    for (UInt j = 0; j < 4u; ++j)
    {
      cand.cu.pus[j].lumaArea = Area(cuArea.x + static_cast<Int>((j & 1u) * hw),
                                     cuArea.y + static_cast<Int>((j >> 1u) * hh),
                                     hw,
                                     hh);
      cand.cu.pus[j].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
    }
  }
  else
  {
    cand.cu.numPUs               = 1u;
    cand.cu.pus[0].lumaArea      = cuArea;
    cand.cu.pus[0].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
  }

  const size_t lumaSamples   = cuArea.size().area();
  const size_t chromaSamples = lumaToChroma420(cuArea.size()).area();
  cand.coeffs[COMPONENT_Y].assign(lumaSamples, 0);
  cand.coeffs[COMPONENT_Cb].assign(chromaSamples, 0);
  cand.coeffs[COMPONENT_Cr].assign(chromaSamples, 0);
  cand.totalBits = 0;
  cand.totalBins = 0;
  cand.totalDist = 0;
  cand.totalCost = MAX_DOUBLE;
}

void publishSubtreeToPcs(Picture&         pic,
                         uint32_t         ctuRsAddr,
                         const Area&      regionArea,
                         const CuSubtree& subtree,
                         const PelStorage& recStorage)
{
  PictureCodingStructure& pcs = pic.pcs;
  pcs.clearRegion(ctuRsAddr, regionArea);

  for (const CuCandidate& cand : subtree.leaves)
  {
    CodingUnit cu = cand.cu;
    cu.cuId       = pcs.computeCuId(ctuRsAddr, cu.lumaArea.pos());

    for (RQTNode& node : cu.rqt.nodes)
    {
      for (uint32_t c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        TransformBlockSlot& slot = node.tb[c];
        if (!slot.present)
        {
          continue;
        }
        const ComponentID comp    = ComponentID(c);
        const uint32_t    candOff = slot.coeffOffset;
        const CCoeffBuf   srcView(cand.coeffs[c].data() + candOff, static_cast<ptrdiff_t>(slot.tbSize.width), slot.tbSize);
        slot.coeffOffset = pcs.computeCoeffOffset(ctuRsAddr, node.lumaArea.pos(), comp);
        pcs.tbCoeffsMutable(comp, slot).copyFrom(srcView);
      }
    }

    pcs.publishCuLeaf(cu);
  }

  const Area clippedArea = regionArea.clipTo(pcs.picWidth(), pcs.picHeight());
  if (!clippedArea.empty())
  {
    const Area localClipped(0, 0, clippedArea.width, clippedArea.height);
    const auto makeView = [&](ComponentID comp) -> CPelBuf
    {
      return recStorage.subPlaneBuf(comp, localClipped);
    };
    pcs.publishRecRegion(clippedArea, makeView(COMPONENT_Y), makeView(COMPONENT_Cb), makeView(COMPONENT_Cr));
  }
}

void copyCuStorageToPic(Picture& pic, const Area& cuArea, const PelStorage& srcStorage)
{
  const Area clipped = cuArea.clipTo(static_cast<uint32_t>(pic.picWidth), static_cast<uint32_t>(pic.picHeight));
  if (clipped.empty())
  {
    return;
  }
  const Area localArea(0, 0, clipped.width, clipped.height);
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp = ComponentID(c);
    pic.recBuf(comp).subBuf(lumaToComponent420(clipped, comp)).copyFrom(srcStorage.subPlaneBuf(comp, localArea));
  }
}

void copyOrgPatch(const Picture& pic, const Area& cuArea, PelStorage& origStorage)
{
  const Area clipped = cuArea.clipTo(static_cast<uint32_t>(pic.picWidth), static_cast<uint32_t>(pic.picHeight));
  if (clipped.empty())
  {
    return;
  }
  const Area localArea(0, 0, clipped.width, clipped.height);
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp = ComponentID(c);
    origStorage.subPlaneBuf(comp, localArea).copyFrom(pic.orgBuf(comp).subBuf(lumaToComponent420(clipped, comp)));
  }
}

void copyChildRecToParentTemp(const PelStorage& childBest, UInt partIdx, PelStorage& parentTemp)
{
  const Size parentSize = parentTemp.lumaSize();
  const UInt hw         = parentSize.width >> 1;
  const UInt hh         = parentSize.height >> 1;
  const Area dstLumaArea(static_cast<Int>((partIdx & 1u) * hw), static_cast<Int>((partIdx >> 1u) * hh), hw, hh);
  for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
  {
    const ComponentID comp = ComponentID(c);
    parentTemp.subPlaneBuf(comp, dstLumaArea).copyFrom(childBest.planeBuf(comp));
  }
}

} // namespace

EncCu::EncCu(TrQuant&      trQuant,
             const RdCost& rdCost,
             UInt          ctuSize,
             UInt          maxTotalCuDepth,
             bool          fastUdiUseMpm,
             UInt          rdPenalty)
  : m_trQuant(trQuant)
  , m_rdCost(rdCost)
  , m_fastUdiUseMpm(fastUdiUseMpm)
  , m_rdPenalty(rdPenalty)
{
  const size_t numLevels = static_cast<size_t>(maxTotalCuDepth) + 1u;
  m_origYuv.resize(numLevels);
  m_recoYuvBest.resize(numLevels);
  m_recoYuvTemp.resize(numLevels);
  for (size_t d = 0; d < numLevels; ++d)
  {
    const uint32_t size = ctuSize >> d;
    m_origYuv[d].create(size, size);
    m_recoYuvBest[d].create(size, size);
    m_recoYuvTemp[d].create(size, size);
  }
}

void EncCu::loadCabac(CabacRdState& cabacRd, uint32_t depth, Int slot)
{
  cabacRd.goOn.load(cabacRd.levels[depth][slot]);
}

void EncCu::storeCabac(CabacRdState& cabacRd, uint32_t depth, Int slot)
{
  cabacRd.goOn.store(cabacRd.levels[depth][slot]);
}

void EncCu::copyCabac(CabacRdState& cabacRd, uint32_t dstDepth, Int dstSlot, uint32_t srcDepth, Int srcSlot)
{
  cabacRd.levels[dstDepth][dstSlot].load(cabacRd.levels[srcDepth][srcSlot]);
}

void EncCu::addSplitFlagCost(const Picture& pic,
                             const Slice&   slice,
                             CabacRdState&  cabacRd,
                             const Area&    cuArea,
                             uint32_t       depth,
                             bool           splitFlag,
                             UInt&          totalBits,
                             UInt&          totalBins)
{
  const UInt maxDiff = slice.sps.log2DiffMaxMinCodingBlockSize;
  cabacRd.goOn.resetBits();
  if (depth < maxDiff)
  {
    const UInt ctuRsAddr = (static_cast<UInt>(cuArea.y) / pic.ctuHeight) * pic.widthInCtus +
                           (static_cast<UInt>(cuArea.x) / pic.ctuWidth);
    const UInt ctx = querySplitFlagContext(pic.pcs,
                                           cuArea.pos(),
                                           static_cast<uint8_t>(depth),
                                           slice.sliceCurStartCtuTsAddr,
                                           pic.tileIdxMap[ctuRsAddr]);
    CABACWriter(cabacRd.goOn).codeSplitFlag(splitFlag, ctx);
  }
  totalBits += cabacRd.goOn.getNumWrittenBits();
  totalBins += cabacRd.goOn.getBinsCoded();
}

void EncCu::compressCtu(Picture& pic, UInt ctuRsAddr, const Slice& slice, CabacRdState& cabacRd)
{
  EDABK_BENCH_BEGIN_CTU_TILE(pic.tileIdxMap[ctuRsAddr]);
  const Position ctuOrig = pic.pcs.ctuOrigin(ctuRsAddr);
  const Area     ctuArea(ctuOrig.x, ctuOrig.y, slice.sps.ctuWidth, slice.sps.ctuHeight);

  CuSubtree  bestSubtree;
  Double     bestCost = MAX_DOUBLE;
  UInt       bestBits = 0;
  UInt       bestBins = 0;
  Distortion bestDist = 0;
  compressCu(pic, slice, ctuRsAddr, ctuArea, 0u, cabacRd, bestSubtree, bestCost, bestBits, bestBins, bestDist);
}

void EncCu::compressCu(Picture&      pic,
                       const Slice&  slice,
                       UInt          ctuRsAddr,
                       const Area&   cuArea,
                       uint32_t      depth,
                       CabacRdState& cabacRd,
                       CuSubtree&    outBestSubtree,
                       Double&       outBestCost,
                       UInt&         outBestBits,
                       UInt&         outBestBins,
                       Distortion&   outBestDist)
{
  const uint32_t picWidth   = static_cast<uint32_t>(pic.picWidth);
  const uint32_t picHeight  = static_cast<uint32_t>(pic.picHeight);
  const bool     isBoundary = (static_cast<uint32_t>(cuArea.x) + cuArea.width > picWidth) ||
                              (static_cast<uint32_t>(cuArea.y) + cuArea.height > picHeight);

  copyOrgPatch(pic, cuArea, m_origYuv[depth]);

  outBestSubtree.leaves.clear();
  outBestCost = MAX_DOUBLE;
  outBestBits = 0;
  outBestBins = 0;
  outBestDist = 0;

  if (!isBoundary)
  {
    checkIntraMode(pic, slice, ctuRsAddr, cuArea, depth, SIZE_2Nx2N, cabacRd,
                   outBestSubtree, outBestCost, outBestBits, outBestBins, outBestDist);

    if (depth == slice.sps.log2DiffMaxMinCodingBlockSize &&
        cuArea.width > (1u << slice.sps.quadtreeTULog2MinSize))
    {
      checkIntraMode(pic, slice, ctuRsAddr, cuArea, depth, SIZE_NxN, cabacRd,
                     outBestSubtree, outBestCost, outBestBits, outBestBins, outBestDist);
    }

    if (outBestCost != MAX_DOUBLE)
    {
      loadCabac(cabacRd, depth, CI_NEXT_BEST);
      addSplitFlagCost(pic, slice, cabacRd, cuArea, depth, false, outBestBits, outBestBins);
      outBestCost = m_rdCost.calcRdCost(outBestBits, outBestDist);
      storeCabac(cabacRd, depth, CI_NEXT_BEST);
    }
  }

  bool splitWon = false;
  if (depth < slice.sps.log2DiffMaxMinCodingBlockSize)
  {
    const uint32_t nextDepth = depth + 1u;
    const UInt     hw        = cuArea.width >> 1;
    const UInt     hh        = cuArea.height >> 1;

    CuSubtree  splitSubtree;
    UInt       splitBits = 0;
    UInt       splitBins = 0;
    Distortion splitDist = 0;

    for (uint32_t partIdx = 0; partIdx < 4u; ++partIdx)
    {
      const Area subArea(cuArea.x + static_cast<Int>((partIdx & 1u) * hw),
                         cuArea.y + static_cast<Int>((partIdx >> 1u) * hh),
                         hw,
                         hh);
      if (static_cast<uint32_t>(subArea.x) < picWidth && static_cast<uint32_t>(subArea.y) < picHeight)
      {
        copyCabac(cabacRd, nextDepth, CI_CURR_BEST, (partIdx == 0u) ? depth : nextDepth,
                  (partIdx == 0u) ? CI_CURR_BEST : CI_NEXT_BEST);

        CuSubtree  subSubtree;
        Double     subCost = MAX_DOUBLE;
        UInt       subBits = 0;
        UInt       subBins = 0;
        Distortion subDist = 0;
        compressCu(pic, slice, ctuRsAddr, subArea, nextDepth, cabacRd,
                   subSubtree, subCost, subBits, subBins, subDist);

        for (CuCandidate& leaf : subSubtree.leaves)
        {
          splitSubtree.leaves.push_back(std::move(leaf));
        }
        splitBits += subBits;
        splitBins += subBins;
        splitDist += subDist;
        copyChildRecToParentTemp(m_recoYuvBest[nextDepth], partIdx, m_recoYuvTemp[depth]);
      }
    }

    loadCabac(cabacRd, nextDepth, CI_NEXT_BEST);
    if (!isBoundary)
    {
      addSplitFlagCost(pic, slice, cabacRd, cuArea, depth, true, splitBits, splitBins);
    }
    const Double splitCost = m_rdCost.calcRdCost(splitBits, splitDist);
    storeCabac(cabacRd, depth, CI_TEMP_BEST);

    if (splitCost < outBestCost)
    {
      splitWon    = true;
      outBestCost = splitCost;
      outBestBits = splitBits;
      outBestBins = splitBins;
      outBestDist = splitDist;
      std::swap(m_recoYuvBest[depth], m_recoYuvTemp[depth]);
      copyCabac(cabacRd, depth, CI_NEXT_BEST, depth, CI_TEMP_BEST);
      outBestSubtree = std::move(splitSubtree);
    }
  }

  copyCuStorageToPic(pic, cuArea, m_recoYuvBest[depth]);
  if (!splitWon)
  {
    publishSubtreeToPcs(pic, ctuRsAddr, cuArea, outBestSubtree, m_recoYuvBest[depth]);
  }
}

void EncCu::checkIntraMode(Picture&      pic,
                           const Slice&  slice,
                           UInt          ctuRsAddr,
                           const Area&   cuArea,
                           uint32_t      depth,
                           PartSize      partSize,
                           CabacRdState& cabacRd,
                           CuSubtree&    bestSubtree,
                           Double&       bestCost,
                           UInt&         bestBits,
                           UInt&         bestBins,
                           Distortion&   bestDist)
{
  CuCandidate cand;
  initCandidate(pic, slice, ctuRsAddr, cuArea, depth, partSize, cand);

  IntraSearch intraSearch(m_trQuant, m_rdCost, cabacRd, m_fastUdiUseMpm, m_rdPenalty);
  intraSearch.estIntraPredLumaQT(pic, slice, m_origYuv[depth], m_recoYuvTemp[depth], cand);

  {
    const Area localArea(0, 0, cuArea.width, cuArea.height);
    pic.recBuf(COMPONENT_Y).subBuf(cuArea).copyFrom(m_recoYuvTemp[depth].subPlaneBuf(COMPONENT_Y, localArea));
  }

  if (pic.chromaFormat != CHROMA_400)
  {
    intraSearch.estIntraPredChromaQT(pic, slice, m_origYuv[depth], m_recoYuvTemp[depth], cand);
  }

  Int lumaPreds[4][NUM_MOST_PROBABLE_MODES] = {};
  for (UInt j = 0; j < cand.cu.numPUs; ++j)
  {
    std::array<int32_t, 3> modelMpm{};
    deriveIntraLumaMPM(pic.pcs, cand.cu.pus[j].lumaArea.pos(), cand.cu.sliceStartCtuTsAddr, cand.cu.tileIdx,
                       &cand.cu, modelMpm);
    for (UInt k = 0; k < NUM_MOST_PROBABLE_MODES; ++k)
    {
      lumaPreds[j][k] = modelMpm[k];
    }
  }

  IntraCoeffSource coeffs;
  coeffs.useRealCoeff = true;
  for (UInt comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
  {
    coeffs.realCoeff[comp] = cand.coeffs[comp].empty() ? nullptr : cand.coeffs[comp].data();
  }

  CABACWriter(cabacRd.goOn).estimateIntraCuBits(cand.cu, slice, lumaPreds, coeffs);
  storeCabac(cabacRd, depth, CI_TEMP_BEST);
  cand.totalBits = cabacRd.goOn.getNumWrittenBits();
  cand.totalBins = cabacRd.goOn.getBinsCoded();
  cand.totalCost = m_rdCost.calcRdCost(cand.totalBits, cand.totalDist);

  if (cand.totalCost < bestCost)
  {
    bestCost = cand.totalCost;
    bestBits = cand.totalBits;
    bestBins = cand.totalBins;
    bestDist = cand.totalDist;
    std::swap(m_recoYuvBest[depth], m_recoYuvTemp[depth]);
    copyCabac(cabacRd, depth, CI_NEXT_BEST, depth, CI_TEMP_BEST);
    bestSubtree.leaves.clear();
    bestSubtree.leaves.push_back(std::move(cand));
  }
}
