/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "CtuStreamPipeline.h"

#include "BinEncoder.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/Picture.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Slice.h"
#include "CommonLib/Unit.h"
#include "EncSlice.h"
#include "FlatEncCu.h"
#include "VLCWriter.h"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace
{

constexpr UInt kDeblockGridLuma = 8u;

bool crossesLoopFilterBoundary(const Picture& pic, UInt rsA, UInt rsB)
{
  const PictureParams& pps = pic.slice(0).pps;
  if (pic.tileIdxMap[rsA] != pic.tileIdxMap[rsB] && !pps.loopFilterAcrossTilesEnabled)
  {
    return false;
  }
  const UInt sliceA = pic.ctuSliceIdx[rsA];
  const UInt sliceB = pic.ctuSliceIdx[rsB];
  if (sliceA != sliceB)
  {
    const Slice& sA = pic.slice(sliceA);
    const Slice& sB = pic.slice(sliceB);
    const Slice& later = (sA.sliceCurStartCtuTsAddr > sB.sliceCurStartCtuTsAddr) ? sA : sB;
    if (!later.lfCrossSliceBoundaryFlag)
    {
      return false;
    }
  }
  return true;
}

void copyRect(CPelBuf src, Position srcPos, PelBuf dst, Position dstPos, UInt width, UInt height)
{
  for (UInt y = 0; y < height; ++y)
  {
    const Pel* s = src.row(static_cast<uint32_t>(srcPos.y) + y) + srcPos.x;
    Pel*       d = dst.row(static_cast<uint32_t>(dstPos.y) + y) + dstPos.x;
    std::memcpy(d, s, static_cast<size_t>(width) * sizeof(Pel));
  }
}

void applySaoSubRectComp(Int                     bitDepth,
                         const SAOOffset&        offParam,
                         const SaoBoundaryAvail& avail,
                         CPelBuf                 srcWin,
                         Position                srcWinOrig,
                         PelBuf                  dstPlane,
                         const Area&             ctuComp,
                         const Area&             subComp)
{
  if (subComp.empty())
  {
    return;
  }
  if (offParam.modeIdc == SAO_MODE_OFF)
  {
    const Position srcPos(subComp.x - srcWinOrig.x, subComp.y - srcWinOrig.y);
    copyRect(srcWin, srcPos, dstPlane, subComp.pos(), subComp.width, subComp.height);
  }
  else
  {
    SampleAdaptiveOffset::offsetSubBlock(bitDepth,
                                         offParam.typeIdc,
                                         offParam.offset,
                                         srcWin,
                                         srcWinOrig,
                                         dstPlane,
                                         ctuComp,
                                         subComp,
                                         avail);
  }
}

} // namespace

PelBuf CtuStreamPipeline::dbfWorkBuf(ComponentID comp)
{
  if (comp == COMPONENT_Y)
  {
    return PelBuf(m_dbfWorkY.data(), static_cast<ptrdiff_t>(kDbfWorkSize_Y), kDbfWorkSize_Y, kDbfWorkSize_Y);
  }
  Pel* p = (comp == COMPONENT_Cb) ? m_dbfWorkCb.data() : m_dbfWorkCr.data();
  return PelBuf(p, static_cast<ptrdiff_t>(kDbfWorkSize_C), kDbfWorkSize_C, kDbfWorkSize_C);
}

CPelBuf CtuStreamPipeline::dbfWorkBuf(ComponentID comp) const
{
  if (comp == COMPONENT_Y)
  {
    return CPelBuf(m_dbfWorkY.data(), static_cast<ptrdiff_t>(kDbfWorkSize_Y), kDbfWorkSize_Y, kDbfWorkSize_Y);
  }
  const Pel* p = (comp == COMPONENT_Cb) ? m_dbfWorkCb.data() : m_dbfWorkCr.data();
  return CPelBuf(p, static_cast<ptrdiff_t>(kDbfWorkSize_C), kDbfWorkSize_C, kDbfWorkSize_C);
}

PelBuf CtuStreamPipeline::saoWorkBuf(ComponentID comp)
{
  if (comp == COMPONENT_Y)
  {
    return PelBuf(m_saoWorkY.data(), static_cast<ptrdiff_t>(kSaoWorkSize_Y), kSaoWorkSize_Y, kSaoWorkSize_Y);
  }
  Pel* p = (comp == COMPONENT_Cb) ? m_saoWorkCb.data() : m_saoWorkCr.data();
  return PelBuf(p, static_cast<ptrdiff_t>(kSaoWorkSize_C), kSaoWorkSize_C, kSaoWorkSize_C);
}

CPelBuf CtuStreamPipeline::saoWorkBuf(ComponentID comp) const
{
  if (comp == COMPONENT_Y)
  {
    return CPelBuf(m_saoWorkY.data(), static_cast<ptrdiff_t>(kSaoWorkSize_Y), kSaoWorkSize_Y, kSaoWorkSize_Y);
  }
  const Pel* p = (comp == COMPONENT_Cb) ? m_saoWorkCb.data() : m_saoWorkCr.data();
  return CPelBuf(p, static_cast<ptrdiff_t>(kSaoWorkSize_C), kSaoWorkSize_C, kSaoWorkSize_C);
}

void CtuStreamPipeline::init(const SequenceParams& sps, const PictureParams& pps, const EncCfg& cfg)
{
  destroy();

  m_sps          = sps;
  m_pps          = pps;
  m_cfg          = cfg;
  m_widthInCtus  = (static_cast<UInt>(sps.picWidth) + sps.ctuWidth - 1u) / sps.ctuWidth;
  m_heightInCtus = (static_cast<UInt>(sps.picHeight) + sps.ctuHeight - 1u) / sps.ctuHeight;
  m_numTileCols  = static_cast<UInt>(pps.numTileColumnsMinus1 + 1);
  m_numTileRows  = static_cast<UInt>(pps.numTileRowsMinus1 + 1);
  m_crossTileSeam = (m_numTileCols > 1u && pps.loopFilterAcrossTilesEnabled);

  const UInt numComps = getNumberValidComponents(sps.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp = ComponentID(c);
    const UInt        csx  = getComponentScaleX(comp, sps.chromaFormat);
    const UInt        csy  = getComponentScaleY(comp, sps.chromaFormat);
    const UInt        picW = static_cast<UInt>(sps.picWidth) >> csx;
    const UInt        picH = static_cast<UInt>(sps.picHeight) >> csy;
    const UInt        ctuH = sps.ctuHeight >> csy;
    const UInt        dbfD = (c == COMPONENT_Y) ? 4u : 2u;

    m_intraAboveRow[c].assign(picW, Pel(0));
    m_intraLeftCol[c].assign(ctuH, Pel(0));

    m_dbfAboveRows[c].assign(static_cast<size_t>(dbfD) * picW, Pel(0));
    m_dbfLeftCols[c].assign(static_cast<size_t>(ctuH) * dbfD, Pel(0));

    m_saoAboveRows[c].assign(static_cast<size_t>(2u) * picW, Pel(0));
    m_saoLeftCols[c].assign(static_cast<size_t>(ctuH + dbfD) * 2u, Pel(0));
    m_saoAboveRightCol[c].assign(static_cast<size_t>(m_widthInCtus) * (dbfD + 2u) * 2u, Pel(0));

    (void)picH;
  }

  m_deferredHorSegs.reserve(64);
  m_nextDeferredHorSegs.reserve(64);

  if (m_crossTileSeam)
  {
    const UInt numSeams = m_numTileCols - 1u;
    m_dbfTileSeamCols.resize(numSeams);
    m_saoTileSeamCols.resize(numSeams);
    m_dbfTileSeamLeftMeta.resize(numSeams);
    m_dbfTileSeamDeferredHor.resize(numSeams);
    m_saoTileSeamReconParam.resize(numSeams);

    for (UInt s = 0; s < numSeams; ++s)
    {
      for (UInt c = 0; c < numComps; ++c)
      {
        const ComponentID comp = ComponentID(c);
        const UInt        csy  = getComponentScaleY(comp, sps.chromaFormat);
        const UInt        picH = static_cast<UInt>(sps.picHeight) >> csy;
        const UInt        dbfD = (c == COMPONENT_Y) ? 4u : 2u;
        m_dbfTileSeamCols[s][c].assign(static_cast<size_t>(picH) * dbfD, Pel(0));
        m_saoTileSeamCols[s][c].assign(static_cast<size_t>(picH) * 2u, Pel(0));
      }
      m_dbfTileSeamLeftMeta[s].resize(static_cast<size_t>(sps.picHeight) >> 2);
      m_dbfTileSeamDeferredHor[s].resize(m_heightInCtus);
      for (auto& segVec : m_dbfTileSeamDeferredHor[s])
      {
        segVec.reserve(64);
      }
      m_saoTileSeamReconParam[s].resize(m_heightInCtus);
    }
  }

  m_saoAboveReconParam.resize(m_widthInCtus);
  m_deferredBlCorner.resize(m_widthInCtus);

  std::vector<UInt> colWidths(m_numTileCols, 0u);
  std::vector<UInt> rowHeights(m_numTileRows, 0u);
  if (m_numTileCols == 1u && m_numTileRows == 1u)
  {
    colWidths[0]  = m_widthInCtus;
    rowHeights[0] = m_heightInCtus;
  }
  else if (pps.tileUniformSpacing)
  {
    for (UInt c = 0u; c < m_numTileCols; ++c)
    {
      colWidths[c] = ((c + 1u) * m_widthInCtus) / m_numTileCols - (c * m_widthInCtus) / m_numTileCols;
    }
    for (UInt r = 0u; r < m_numTileRows; ++r)
    {
      rowHeights[r] = ((r + 1u) * m_heightInCtus) / m_numTileRows - (r * m_heightInCtus) / m_numTileRows;
    }
  }
  else
  {
    UInt cumW = 0u;
    for (UInt c = 0u; c + 1u < m_numTileCols; ++c)
    {
      colWidths[c] = pps.tileColumnWidths[c];
      cumW += colWidths[c];
    }
    colWidths[m_numTileCols - 1u] = m_widthInCtus - cumW;

    UInt cumH = 0u;
    for (UInt r = 0u; r + 1u < m_numTileRows; ++r)
    {
      rowHeights[r] = pps.tileRowHeights[r];
      cumH += rowHeights[r];
    }
    rowHeights[m_numTileRows - 1u] = m_heightInCtus - cumH;
  }

  const UInt numSubstreamRows = pps.entropyCodingSyncEnabled ? m_heightInCtus : m_numTileRows;
  m_substreams.resize(static_cast<size_t>(m_numTileCols) * static_cast<size_t>(numSubstreamRows));

  std::vector<size_t> substreamCtus(m_substreams.size(), 1u);
  if (pps.entropyCodingSyncEnabled)
  {
    UInt tileTopRow = 0u;
    for (UInt r = 0u; r < m_numTileRows; ++r)
    {
      const UInt rH = rowHeights[r];
      for (UInt c = 0u; c < m_numTileCols; ++c)
      {
        const size_t baseIdx = static_cast<size_t>(tileTopRow) * m_numTileCols + static_cast<size_t>(rH) * c;
        for (UInt dy = 0u; dy < rH; ++dy)
        {
          substreamCtus[baseIdx + dy] = colWidths[c];
        }
      }
      tileTopRow += rH;
    }
  }
  else
  {
    for (UInt r = 0u; r < m_numTileRows; ++r)
    {
      for (UInt c = 0u; c < m_numTileCols; ++c)
      {
        const size_t tIdx   = static_cast<size_t>(r) * m_numTileCols + c;
        substreamCtus[tIdx] = static_cast<size_t>(colWidths[c]) * rowHeights[r];
      }
    }
  }

#ifndef NDEBUG
  m_reservedSubstreamCaps.resize(m_substreams.size());
#endif
  for (size_t s = 0u; s < m_substreams.size(); ++s)
  {
    const size_t ctusInSub = std::max<size_t>(1u, substreamCtus[s]);
    m_substreams[s].getFIFO().reserve(std::max<size_t>(65536u, ctusInSub * kMaxCabacBytesPerCtu8Bit));
#ifndef NDEBUG
    m_reservedSubstreamCaps[s] = m_substreams[s].getFIFO().capacity();
#endif
  }
  const size_t totalCtus = static_cast<size_t>(m_widthInCtus) * m_heightInCtus;
  m_ctuGrid.resize(totalCtus);
  {
    std::vector<UInt> colStart(m_numTileCols, 0u);
    for (UInt c = 1u; c < m_numTileCols; ++c)
    {
      colStart[c] = colStart[c - 1u] + colWidths[c - 1u];
    }
    UInt rowStart = 0u;
    for (UInt tr = 0u; tr < m_numTileRows; ++tr)
    {
      const UInt rH = rowHeights[tr];
      for (UInt tc = 0u; tc < m_numTileCols; ++tc)
      {
        const UInt cX0 = colStart[tc];
        const UInt cX1 = cX0 + colWidths[tc];
        for (UInt dy = 0u; dy < rH; ++dy)
        {
          const UInt cy = rowStart + dy;
          for (UInt cx = cX0; cx < cX1; ++cx)
          {
            m_ctuGrid[static_cast<size_t>(cy) * m_widthInCtus + cx] = { cx, cy, tc, cX0, cX1 };
          }
        }
      }
      rowStart += rH;
    }
  }
  m_sliceBs.getFIFO().reserve(
    std::max<size_t>(65536u, totalCtus * kMaxCabacBytesPerCtu8Bit + kSliceHeaderReserveBytes));
#ifndef NDEBUG
  m_reservedSliceBsCap = m_sliceBs.getFIFO().capacity();
#endif

  m_initialized = true;
}

void CtuStreamPipeline::destroy()
{
  for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
  {
    m_intraAboveRow[c].clear();
    m_intraLeftCol[c].clear();
    m_dbfAboveRows[c].clear();
    m_dbfLeftCols[c].clear();
    m_saoAboveRows[c].clear();
    m_saoLeftCols[c].clear();
    m_saoAboveRightCol[c].clear();
  }
  m_deferredHorSegs.clear();
  m_nextDeferredHorSegs.clear();
  m_dbfTileSeamCols.clear();
  m_dbfTileSeamLeftMeta.clear();
  m_dbfTileSeamDeferredHor.clear();
  m_saoAboveReconParam.clear();
  m_deferredBlCorner.clear();
  m_saoTileSeamReconParam.clear();
  m_saoTileSeamCols.clear();
  m_substreams.clear();
  m_sliceBs.clear();
  m_ctuGrid.clear();
#ifndef NDEBUG
  m_reservedSubstreamCaps.clear();
  m_reservedSliceBsCap = 0u;
#endif
  m_initialized = false;
}

void CtuStreamPipeline::resetFrameLineBuffers()
{
  m_intraAboveLeft.fill(Pel(0));
  for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
  {
    std::fill(m_intraAboveRow[c].begin(), m_intraAboveRow[c].end(), Pel(0));
    std::fill(m_intraLeftCol[c].begin(), m_intraLeftCol[c].end(), Pel(0));
    std::fill(m_dbfAboveRows[c].begin(), m_dbfAboveRows[c].end(), Pel(0));
    std::fill(m_dbfLeftCols[c].begin(), m_dbfLeftCols[c].end(), Pel(0));
    std::fill(m_saoAboveRows[c].begin(), m_saoAboveRows[c].end(), Pel(0));
    std::fill(m_saoLeftCols[c].begin(), m_saoLeftCols[c].end(), Pel(0));
    std::fill(m_saoAboveRightCol[c].begin(), m_saoAboveRightCol[c].end(), Pel(0));
    m_saoLeftTopCorner[c].fill(Pel(0));
  }
  m_deferredHorSegs.clear();
  m_nextDeferredHorSegs.clear();
  m_saoLeftReconParam.reset();
  m_saoAboveLeftReconParam.reset();
  for (DeferredCornerSao& d : m_deferredBlCorner)
  {
    d = DeferredCornerSao{};
  }
  for (SAOBlkParam& p : m_saoAboveReconParam)
  {
    p.reset();
  }
  if (m_crossTileSeam)
  {
    for (size_t s = 0; s < m_dbfTileSeamDeferredHor.size(); ++s)
    {
      for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        std::fill(m_dbfTileSeamCols[s][c].begin(), m_dbfTileSeamCols[s][c].end(), Pel(0));
        std::fill(m_saoTileSeamCols[s][c].begin(), m_saoTileSeamCols[s][c].end(), Pel(0));
      }
      std::fill(m_dbfTileSeamLeftMeta[s].begin(), m_dbfTileSeamLeftMeta[s].end(), SeamCuMeta{});
      for (auto& v : m_dbfTileSeamDeferredHor[s])
      {
        v.clear();
      }
      for (SAOBlkParam& p : m_saoTileSeamReconParam[s])
      {
        p.reset();
      }
    }
  }
}

CtuStreamPipeline::CtuContext CtuStreamPipeline::makeCtuContext(const Picture& pic, UInt ctuTsAddr) const
{
  CtuContext ctx;
  ctx.ctuRsAddr              = pic.ctuTsToRsAddrMap[ctuTsAddr];
  const CtuGridCoord& coord  = m_ctuGrid[ctx.ctuRsAddr];
  ctx.cx                     = coord.cx;
  ctx.cy                     = coord.cy;
  ctx.tileIdx                = pic.tileIdxMap[ctx.ctuRsAddr];
  ctx.tileCol                = coord.tileCol;
  ctx.isLeftOfTile           = (ctx.cx == coord.tileX0 && ctx.cx > 0u);
  ctx.isRightOfTile          = (ctx.cx + 1u == coord.tileX1 && (ctx.cx + 1u) < m_widthInCtus);

  ctx.ctuX0 = ctx.cx * m_sps.ctuWidth;
  ctx.ctuY0 = ctx.cy * m_sps.ctuHeight;
  const Area ctuFullArea(static_cast<Int>(ctx.ctuX0), static_cast<Int>(ctx.ctuY0), m_sps.ctuWidth, m_sps.ctuHeight);
  ctx.clippedCtu = ctuFullArea.clipTo(static_cast<uint32_t>(pic.picWidth), static_cast<uint32_t>(pic.picHeight));
  ctx.ctuW       = ctx.clippedCtu.width;
  ctx.ctuH       = ctx.clippedCtu.height;

  ctx.crossLeftDbf  = (ctx.cx > 0u) && crossesLoopFilterBoundary(pic, ctx.ctuRsAddr - 1u, ctx.ctuRsAddr);
  ctx.crossRightDbf = (ctx.cx + 1u < m_widthInCtus) && crossesLoopFilterBoundary(pic, ctx.ctuRsAddr, ctx.ctuRsAddr + 1u);
  ctx.crossAboveDbf = (ctx.cy > 0u) && crossesLoopFilterBoundary(pic, ctx.ctuRsAddr - m_widthInCtus, ctx.ctuRsAddr);
  ctx.crossBelowDbf = (ctx.cy + 1u < m_heightInCtus) && crossesLoopFilterBoundary(pic, ctx.ctuRsAddr, ctx.ctuRsAddr + m_widthInCtus);
  // At a tile-row boundary the below-left CTU can still be pending across a vertical
  // tile seam. Save the corner only for a later CTU in tile scan, and load it symmetrically.
  ctx.crossBelowLeftDbf = ctx.crossLeftDbf && (ctx.cy + 1u < m_heightInCtus) &&
                          pic.ctuRsToTsAddrMap[ctx.ctuRsAddr + m_widthInCtus - 1u] > ctuTsAddr &&
                          crossesLoopFilterBoundary(pic, ctx.ctuRsAddr - 1u, ctx.ctuRsAddr - 1u + m_widthInCtus);
  ctx.crossAboveRightDbf = ctx.crossAboveDbf && (ctx.cx + 1u < m_widthInCtus) &&
                           pic.ctuRsToTsAddrMap[ctx.ctuRsAddr - m_widthInCtus + 1u] < ctuTsAddr &&
                           crossesLoopFilterBoundary(pic, ctx.ctuRsAddr - m_widthInCtus, ctx.ctuRsAddr - m_widthInCtus + 1u);
  ctx.deferRightDbf = ctx.crossRightDbf;
  ctx.deferBelowDbf = ctx.crossBelowDbf;
  return ctx;
}

void CtuStreamPipeline::runStage1Intra(Picture&                                      pic,
                                       const Slice&                                  curSlice,
                                       const CtuContext&                             ctx,
                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                                       FlatEncCu&                                    flatEncCu)
{
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);

  IntraStreamRefs intraRefs;
  for (UInt c = 0; c < numComps; ++c)
  {
    intraRefs.aboveRow[c]  = (ctx.cy > 0u) ? m_intraAboveRow[c].data() : nullptr;
    intraRefs.leftCol[c]   = (ctx.cx > 0u) ? m_intraLeftCol[c].data() : nullptr;
    intraRefs.aboveLeft[c] = (ctx.cx > 0u && ctx.cy > 0u) ? m_intraAboveLeft[c] : Pel(0);
  }

  flatEncCu.compressCtuStreaming(pic, ctx.ctuRsAddr, curSlice, orgFrame, intraRefs);

  // Update Intra line buffers (save Above-Left before overwriting above row!).
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp   = ComponentID(c);
    const UInt        csx    = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy    = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        compX0 = ctx.ctuX0 >> csx;
    const UInt        compW  = ctx.ctuW >> csx;
    const UInt        compH  = ctx.ctuH >> csy;
    const CPelBuf     preDbf = flatEncCu.lastCtuPreDbfBuf(comp, ctx.clippedCtu);

    if (ctx.cy > 0u && (ctx.cx + 1u) < m_widthInCtus && compW == (m_sps.ctuWidth >> csx))
    {
      m_intraAboveLeft[c] = m_intraAboveRow[c][compX0 + compW - 1u];
    }
    else
    {
      m_intraAboveLeft[c] = Pel(0);
    }

    std::memcpy(m_intraAboveRow[c].data() + compX0,
                preDbf.row(compH - 1u),
                static_cast<size_t>(compW) * sizeof(Pel));

    const UInt rightCol = compW - 1u;
    for (UInt ly = 0; ly < compH; ++ly)
    {
      m_intraLeftCol[c][ly] = preDbf.at(rightCol, ly);
    }
  }
}

void CtuStreamPipeline::runStage2Deblocking(const Picture&    pic,
                                            const Slice&      curSlice,
                                            const CtuContext& ctx,
                                            const FlatEncCu&  flatEncCu)
{
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);

  // Load m_dbfWork: [4..4+cw) x [4..4+ch) Y, [2..2+cw) x [2..2+ch) C.
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        dbfD     = (c == COMPONENT_Y) ? 4u : 2u;
    const UInt        cx0      = ctx.ctuX0 >> csx;
    const UInt        cy0      = ctx.ctuY0 >> csy;
    const UInt        cw       = ctx.ctuW >> csx;
    const UInt        ch       = ctx.ctuH >> csy;
    const UInt        picCompW = static_cast<UInt>(pic.picWidth) >> csx;

    PelBuf        dstWork = dbfWorkBuf(comp);
    const CPelBuf preDbf  = flatEncCu.lastCtuPreDbfBuf(comp, ctx.clippedCtu);
    copyRect(preDbf, Position(0, 0), dstWork, Position(static_cast<Int>(dbfD), static_cast<Int>(dbfD)), cw, ch);

    if (ctx.crossAboveDbf)
    {
      for (UInt ry = 0; ry < dbfD; ++ry)
      {
        std::memcpy(dstWork.row(ry) + dbfD,
                    m_dbfAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + cx0,
                    static_cast<size_t>(cw) * sizeof(Pel));
      }
    }

    if (ctx.crossLeftDbf)
    {
      if (ctx.isLeftOfTile)
      {
        const UInt  seamIdx  = ctx.tileCol - 1u;
        const auto& seamCols = m_dbfTileSeamCols[seamIdx][c];
        const UInt  yStart   = ctx.crossAboveDbf ? (cy0 - dbfD) : cy0;
        const UInt  yEnd     = cy0 + ch;
        for (UInt gy = yStart; gy < yEnd; ++gy)
        {
          const UInt wy = (gy + dbfD) - cy0;
          std::memcpy(dstWork.row(wy), seamCols.data() + static_cast<size_t>(gy) * dbfD, static_cast<size_t>(dbfD) * sizeof(Pel));
        }
      }
      else
      {
        const auto& leftCols = m_dbfLeftCols[c];
        for (UInt ly = 0; ly < ch; ++ly)
        {
          std::memcpy(dstWork.row(dbfD + ly), leftCols.data() + static_cast<size_t>(ly) * dbfD, static_cast<size_t>(dbfD) * sizeof(Pel));
        }
        if (ctx.crossAboveDbf)
        {
          for (UInt ry = 0; ry < dbfD; ++ry)
          {
            std::memcpy(dstWork.row(ry),
                        m_dbfAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + (cx0 - dbfD),
                        static_cast<size_t>(dbfD) * sizeof(Pel));
          }
        }
      }
    }
  }

  const bool dbDisable      = curSlice.deblockingFilterDisable;
  const bool lfAcrossTiles  = curSlice.pps.loopFilterAcrossTilesEnabled;
  const bool lfCrossSlice   = curSlice.lfCrossSliceBoundaryFlag;
  const Int  betaOffDiv2    = curSlice.deblockingFilterBetaOffsetDiv2;
  const Int  tcOffDiv2      = curSlice.deblockingFilterTcOffsetDiv2;
  const Int  bitDepthLuma   = curSlice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
  const Int  bitDepthChroma = curSlice.sps.bitDepths.recon[CHANNEL_TYPE_CHROMA];
  const Int  chromaQpOffCb  = curSlice.pps.chromaQpOffset[COMPONENT_Cb];
  const Int  chromaQpOffCr  = curSlice.pps.chromaQpOffset[COMPONENT_Cr];

  auto runSeg = [&](ComponentID compId, UInt frameX, UInt frameY, DeblockEdgeDir dir,
                    UInt len, Int qpP, Int qpQ,
                    bool segDisable, Int segBetaDiv2, Int segTcDiv2, Int segCbOff, Int segCrOff)
  {
    if (segDisable)
    {
      return;
    }
    const Int  bd         = isLuma(compId) ? bitDepthLuma : bitDepthChroma;
    const Int  cq         = (compId == COMPONENT_Cb) ? segCbOff : ((compId == COMPONENT_Cr) ? segCrOff : 0);
    const UInt localLumaX = frameX - ctx.ctuX0 + 4u;
    const UInt localLumaY = frameY - ctx.ctuY0 + 4u;
    filterDeblockSegment(dbfWorkBuf(compId),
                         pic.chromaFormat,
                         bd,
                         cq,
                         segBetaDiv2,
                         segTcDiv2,
                         localLumaX,
                         localLumaY,
                         dir,
                         compId,
                         2u,
                         qpP,
                         qpQ,
                         len);
  };

  // Step 2A: EDGE_VER for current CTU
  if (!dbDisable)
  {
    pic.pcs.traverseCtuLeaves(ctx.ctuRsAddr, [&](const CodingUnit& cu, bool) {
      std::array<std::array<bool, 16>, 16> boundary{};
      auto markVer = [&](const Area& a) {
        const UInt bx = (a.x - cu.lumaArea.x) >> 2;
        const UInt by = (a.y - cu.lumaArea.y) >> 2;
        for (UInt i = 0; i < (a.height >> 2); ++i)
        {
          boundary[bx][by + i] = true;
        }
      };
      for (UInt j = 0; j < cu.numPUs; ++j)
      {
        markVer(cu.pus[j].lumaArea);
      }
      for (const RQTNode& node : cu.rqt.nodes)
      {
        if (!node.isSplit)
        {
          markVer(node.lumaArea);
        }
      }

      for (UInt edge = 0; edge < cu.lumaArea.width; edge += kDeblockGridLuma)
      {
        const UInt line = static_cast<UInt>(cu.lumaArea.x) + edge;
        if (line == 0u)
        {
          continue;
        }
        const bool doChroma = ((line % (2u * kDeblockGridLuma)) == 0u) && (pic.chromaFormat != CHROMA_400);
        for (UInt pos = 0; pos < cu.lumaArea.width; pos += 4u)
        {
          if (!boundary[edge >> 2][pos >> 2])
          {
            continue;
          }
          const UInt y           = static_cast<UInt>(cu.lumaArea.y) + pos;
          Int        pQp         = 0;
          uint32_t   pTile       = 0;
          uint32_t   pSliceStart = 0;

          if (ctx.isLeftOfTile && line == ctx.ctuX0)
          {
            if (!lfAcrossTiles)
            {
              continue;
            }
            const UInt        seamIdx = ctx.tileCol - 1u;
            const SeamCuMeta& meta    = m_dbfTileSeamLeftMeta[seamIdx][y >> 2];
            pQp                       = meta.qp;
            pTile                     = meta.tileIdx;
            pSliceStart               = meta.sliceStartCtuTsAddr;
          }
          else
          {
            const CodingUnit* p = pic.pcs.cuAtLuma(Position(static_cast<Int>(line) - 1, static_cast<Int>(y)));
            assert(p != nullptr);
            pQp         = p->qp;
            pTile       = p->tileIdx;
            pSliceStart = p->sliceStartCtuTsAddr;
          }

          if (cu.tileIdx != pTile && !lfAcrossTiles)
          {
            continue;
          }
          if (cu.sliceStartCtuTsAddr != pSliceStart && !lfCrossSlice)
          {
            continue;
          }

          runSeg(COMPONENT_Y, line, y, EDGE_VER, 4u, pQp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
          if (doChroma)
          {
            runSeg(COMPONENT_Cb, line, y, EDGE_VER, 2u, pQp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
            runSeg(COMPONENT_Cr, line, y, EDGE_VER, 2u, pQp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
          }
        }
      }
    });
  }

  // Step 2B: Execute deferred EDGE_HOR from left neighbor on [ctuX0 - 4 .. ctuX0 - 1]
  if (ctx.crossLeftDbf)
  {
    const std::vector<DeferredHorSeg>& segs =
      ctx.isLeftOfTile ? m_dbfTileSeamDeferredHor[ctx.tileCol - 1u][ctx.cy] : m_deferredHorSegs;
    for (const DeferredHorSeg& seg : segs)
    {
      if (!seg.chroma)
      {
        runSeg(COMPONENT_Y, seg.x, seg.y, EDGE_HOR, 4u, seg.qpP, seg.qpQ,
               seg.deblockingDisable, seg.betaOffsetDiv2, seg.tcOffsetDiv2, seg.chromaQpOffsetCb, seg.chromaQpOffsetCr);
      }
      else if (pic.chromaFormat != CHROMA_400)
      {
        runSeg(COMPONENT_Cb, seg.x, seg.y, EDGE_HOR, 2u, seg.qpP, seg.qpQ,
               seg.deblockingDisable, seg.betaOffsetDiv2, seg.tcOffsetDiv2, seg.chromaQpOffsetCb, seg.chromaQpOffsetCr);
        runSeg(COMPONENT_Cr, seg.x, seg.y, EDGE_HOR, 2u, seg.qpP, seg.qpQ,
               seg.deblockingDisable, seg.betaOffsetDiv2, seg.tcOffsetDiv2, seg.chromaQpOffsetCb, seg.chromaQpOffsetCr);
      }
    }
  }

  // Step 2C: Execute EDGE_HOR for current CTU on non-deferred cols and defer rightmost 4 cols if needed
  m_nextDeferredHorSegs.clear();
  if (!dbDisable)
  {
    pic.pcs.traverseCtuLeaves(ctx.ctuRsAddr, [&](const CodingUnit& cu, bool) {
      std::array<std::array<bool, 16>, 16> boundary{};
      auto markHor = [&](const Area& a) {
        const UInt bx = (a.x - cu.lumaArea.x) >> 2;
        const UInt by = (a.y - cu.lumaArea.y) >> 2;
        for (UInt i = 0; i < (a.width >> 2); ++i)
        {
          boundary[by][bx + i] = true;
        }
      };
      for (UInt j = 0; j < cu.numPUs; ++j)
      {
        markHor(cu.pus[j].lumaArea);
      }
      for (const RQTNode& node : cu.rqt.nodes)
      {
        if (!node.isSplit)
        {
          markHor(node.lumaArea);
        }
      }

      for (UInt edge = 0; edge < cu.lumaArea.height; edge += kDeblockGridLuma)
      {
        const UInt line = static_cast<UInt>(cu.lumaArea.y) + edge;
        if (line == 0u)
        {
          continue;
        }
        const bool doChroma = ((line % (2u * kDeblockGridLuma)) == 0u) && (pic.chromaFormat != CHROMA_400);
        for (UInt pos = 0; pos < cu.lumaArea.width; pos += 4u)
        {
          if (!boundary[edge >> 2][pos >> 2])
          {
            continue;
          }
          const UInt        x = static_cast<UInt>(cu.lumaArea.x) + pos;
          const CodingUnit* p = pic.pcs.cuAtLuma(Position(static_cast<Int>(x), static_cast<Int>(line) - 1));
          assert(p != nullptr);
          if (cu.tileIdx != p->tileIdx && !lfAcrossTiles)
          {
            continue;
          }
          if (cu.sliceStartCtuTsAddr != p->sliceStartCtuTsAddr && !lfCrossSlice)
          {
            continue;
          }

          if (ctx.deferRightDbf && x >= ctx.ctuX0 + ctx.ctuW - 4u)
          {
            m_nextDeferredHorSegs.push_back(
              { x, line, false, p->qp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr });
            if (doChroma)
            {
              m_nextDeferredHorSegs.push_back(
                { x, line, true, p->qp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr });
            }
          }
          else
          {
            runSeg(COMPONENT_Y, x, line, EDGE_HOR, 4u, p->qp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
            if (doChroma)
            {
              runSeg(COMPONENT_Cb, x, line, EDGE_HOR, 2u, p->qp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
              runSeg(COMPONENT_Cr, x, line, EDGE_HOR, 2u, p->qp, cu.qp, dbDisable, betaOffDiv2, tcOffDiv2, chromaQpOffCb, chromaQpOffCr);
            }
          }
        }
      }
    });
  }

  // Save deferred horizontal segments & DBF line/left/seam buffers
  if (ctx.deferRightDbf)
  {
    assert(m_nextDeferredHorSegs.size() <= 64u);
    if (ctx.isRightOfTile)
    {
      const UInt seamIdx = ctx.tileCol;
      m_dbfTileSeamDeferredHor[seamIdx][ctx.cy].assign(m_nextDeferredHorSegs.begin(), m_nextDeferredHorSegs.end());
      for (UInt py = 0; py < ctx.ctuH; py += 4u)
      {
        const CodingUnit* rightEdgeCu =
          pic.pcs.cuAtLuma(Position(static_cast<Int>(ctx.ctuX0 + ctx.ctuW - 1u), static_cast<Int>(ctx.ctuY0 + py)));
        assert(rightEdgeCu != nullptr);
        m_dbfTileSeamLeftMeta[seamIdx][(ctx.ctuY0 + py) >> 2] = {
          static_cast<Int>(rightEdgeCu->qp), rightEdgeCu->tileIdx, rightEdgeCu->sliceStartCtuTsAddr
        };
      }
    }
    else
    {
      m_deferredHorSegs.swap(m_nextDeferredHorSegs);
    }
  }
  else
  {
    m_deferredHorSegs.clear();
  }

  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        dbfD     = (c == COMPONENT_Y) ? 4u : 2u;
    const UInt        cx0      = ctx.ctuX0 >> csx;
    const UInt        cy0      = ctx.ctuY0 >> csy;
    const UInt        cw       = ctx.ctuW >> csx;
    const UInt        ch       = ctx.ctuH >> csy;
    const UInt        cx1      = cx0 + cw;
    const UInt        cy1      = cy0 + ch;
    const UInt        picCompW = static_cast<UInt>(pic.picWidth) >> csx;
    const CPelBuf     srcWork  = dbfWorkBuf(comp);

    if (ctx.deferRightDbf)
    {
      if (ctx.isRightOfTile)
      {
        auto& seamCols = m_dbfTileSeamCols[ctx.tileCol][c];
        for (UInt ly = 0; ly < ch; ++ly)
        {
          std::memcpy(seamCols.data() + static_cast<size_t>(cy0 + ly) * dbfD,
                      srcWork.row(dbfD + ly) + cw,
                      static_cast<size_t>(dbfD) * sizeof(Pel));
        }
      }
      else
      {
        auto& leftCols = m_dbfLeftCols[c];
        for (UInt ly = 0; ly < ch; ++ly)
        {
          std::memcpy(leftCols.data() + static_cast<size_t>(ly) * dbfD,
                      srcWork.row(dbfD + ly) + cw,
                      static_cast<size_t>(dbfD) * sizeof(Pel));
        }
      }
    }

    if (ctx.isLeftOfTile && ctx.crossLeftDbf)
    {
      auto&      seamCols = m_dbfTileSeamCols[ctx.tileCol - 1u][c];
      const UInt yStart   = ctx.crossAboveDbf ? (cy0 - dbfD) : cy0;
      const UInt yEnd     = cy1;
      for (UInt gy = yStart; gy < yEnd; ++gy)
      {
        const UInt wy = (gy + dbfD) - cy0;
        std::memcpy(seamCols.data() + static_cast<size_t>(gy) * dbfD,
                    srcWork.row(wy),
                    static_cast<size_t>(dbfD) * sizeof(Pel));
      }
    }

    if (ctx.deferBelowDbf)
    {
      const UInt saveFx0 = (ctx.isLeftOfTile || !ctx.crossLeftDbf) ? cx0 : (cx0 - dbfD);
      const UInt saveFx1 = ctx.deferRightDbf ? (cx1 - dbfD) : cx1;
      const UInt saveW   = saveFx1 - saveFx0;
      const UInt srcOffX = (saveFx0 - cx0) + dbfD;
      for (UInt ry = 0; ry < dbfD; ++ry)
      {
        std::memcpy(m_dbfAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + saveFx0,
                    srcWork.row(ch + ry) + srcOffX,
                    static_cast<size_t>(saveW) * sizeof(Pel));
      }
    }
    else if (ctx.crossBelowLeftDbf)
    {
      for (UInt ry = 0; ry < dbfD; ++ry)
      {
        std::memcpy(m_dbfAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + (cx0 - dbfD),
                    srcWork.row(ch + ry),
                    static_cast<size_t>(dbfD) * sizeof(Pel));
      }
    }
  }
}

void CtuStreamPipeline::runStage3SaoDecisionAndCabac(Picture&                       pic,
                                                      Slice&                         curSlice,
                                                      UInt                           ctuTsAddr,
                                                      const CtuContext&              ctx,
                                                      const FlatEncCu&               flatEncCu,
                                                      EncSlice&                      encSlice,
                                                      BinEncoder&                    binEncoder,
                                                      const StaticRateTable&         rateTable,
                                                      const Bool*                    sliceSaoEnabled,
                                                      int64_t                        lambdaYQ16,
                                                      const std::array<int64_t, 2>&  lambdaChromaQ16,
                                                      const std::array<uint32_t, 2>& chromaWeightQ12,
                                                      SAOBlkParam&                   outCodedSao,
                                                      SAOBlkParam&                   outReconSao)
{
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);

  if (m_cfg.useSAO)
  {
    const SaoBoundaryAvail curSaoAvail = pic.deriveLoopFilterBoundaryAvail(static_cast<Int>(ctx.ctuRsAddr));
    std::array<CPelBuf, MAX_NUM_COMPONENT>  orgCtuArr;
    std::array<CPelBuf, MAX_NUM_COMPONENT>  postDbfWinArr;
    std::array<Position, MAX_NUM_COMPONENT> postDbfOrigArr;
    std::array<CPelBuf, MAX_NUM_COMPONENT>  preDbfCtuArr;

    for (UInt c = 0; c < numComps; ++c)
    {
      const ComponentID comp = ComponentID(c);
      const UInt        csx  = getComponentScaleX(comp, pic.chromaFormat);
      const UInt        csy  = getComponentScaleY(comp, pic.chromaFormat);
      const Int         dbfD = (c == COMPONENT_Y) ? 4 : 2;
      orgCtuArr[c]           = flatEncCu.lastCtuOrigBuf(comp, ctx.clippedCtu);
      preDbfCtuArr[c]        = flatEncCu.lastCtuPreDbfBuf(comp, ctx.clippedCtu);
      postDbfWinArr[c]       = dbfWorkBuf(comp);
      postDbfOrigArr[c]      = Position(static_cast<Int>(ctx.ctuX0 >> csx) - dbfD,
                                        static_cast<Int>(ctx.ctuY0 >> csy) - dbfD);
    }

    const bool statDeferRight = (ctx.ctuX0 + ctx.ctuW < static_cast<UInt>(pic.picWidth));
    const bool statDeferBelow = (ctx.ctuY0 + ctx.ctuH < static_cast<UInt>(pic.picHeight));

    EncSampleAdaptiveOffset::StreamingCtuSaoStats ctuStats{};
    EncSampleAdaptiveOffset::collectCtuStatsStreaming(pic.chromaFormat,
                                                      curSlice.sps.bitDepths,
                                                      m_cfg.saoLcuBoundary,
                                                      orgCtuArr,
                                                      postDbfWinArr,
                                                      postDbfOrigArr,
                                                      preDbfCtuArr,
                                                      ctx.clippedCtu,
                                                      curSaoAvail,
                                                      statDeferRight,
                                                      statDeferBelow,
                                                      ctuStats);

    const SAOBlkParam* leftReconPtr = nullptr;
    if (ctx.cx > 0u && pic.getSAOMergeAvailability(static_cast<Int>(ctx.ctuRsAddr), static_cast<Int>(ctx.ctuRsAddr - 1u)))
    {
      leftReconPtr = ctx.isLeftOfTile ? &m_saoTileSeamReconParam[ctx.tileCol - 1u][ctx.cy] : &m_saoLeftReconParam;
    }
    const SAOBlkParam* aboveReconPtr = nullptr;
    if (ctx.cy > 0u && pic.getSAOMergeAvailability(static_cast<Int>(ctx.ctuRsAddr), static_cast<Int>(ctx.ctuRsAddr - m_widthInCtus)))
    {
      aboveReconPtr = &m_saoAboveReconParam[ctx.cx];
    }

    EncSampleAdaptiveOffset::decideSingleCtuFixedPoint(pic.chromaFormat,
                                                         curSlice.sps.bitDepths,
                                                         sliceSaoEnabled,
                                                         ctuStats,
                                                         rateTable,
                                                         lambdaYQ16,
                                                         lambdaChromaQ16,
                                                         chromaWeightQ12,
                                                         leftReconPtr,
                                                         aboveReconPtr,
                                                         outCodedSao,
                                                         outReconSao);
  }

  encSlice.encodeSingleCtu(pic, curSlice, ctuTsAddr, m_cfg.useSAO ? &outCodedSao : nullptr, binEncoder, m_substreams.data());
}

void CtuStreamPipeline::runStage4SaoRecon(const Picture&     pic,
                                          const Slice&       curSlice,
                                          const CtuContext&  ctx,
                                          const SAOBlkParam& curReconSao,
                                          Picture&           outRecPic)
{
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);

  CPelBuf  saoWin[MAX_NUM_COMPONENT];
  Position saoWinOrig[MAX_NUM_COMPONENT];

  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        dbfD     = (c == COMPONENT_Y) ? 4u : 2u;
    const UInt        saoD     = dbfD + 1u;
    const UInt        cx0      = ctx.ctuX0 >> csx;
    const UInt        cy0      = ctx.ctuY0 >> csy;
    const UInt        cw       = ctx.ctuW >> csx;
    const UInt        ch       = ctx.ctuH >> csy;
    const UInt        cx1      = cx0 + cw;
    const UInt        picCompW = static_cast<UInt>(pic.picWidth) >> csx;

    const UInt fx0 = ctx.crossLeftDbf ? (cx0 - dbfD) : cx0;
    const UInt fx1 = ctx.deferRightDbf ? (cx1 - dbfD) : cx1;
    const UInt fy0 = ctx.crossAboveDbf ? (cy0 - dbfD) : cy0;
    const UInt fy1 = ctx.deferBelowDbf ? (cy0 + ch - dbfD) : (cy0 + ch);

    const Int winOrigX = static_cast<Int>(cx0) - static_cast<Int>(saoD + 1u);
    const Int winOrigY = static_cast<Int>(cy0) - static_cast<Int>(saoD + 1u);
    saoWinOrig[c]      = Position(winOrigX, winOrigY);

    PelBuf        dstSao = saoWorkBuf(comp);
    const CPelBuf srcDbf = dbfWorkBuf(comp);

    // 1. Copy finalized core [fx0..fx1) x [fy0..fy1) from m_dbfWork
    copyRect(srcDbf,
             Position(static_cast<Int>(fx0) - static_cast<Int>(cx0) + static_cast<Int>(dbfD),
                      static_cast<Int>(fy0) - static_cast<Int>(cy0) + static_cast<Int>(dbfD)),
             dstSao,
             Position(static_cast<Int>(fx0) - winOrigX, static_cast<Int>(fy0) - winOrigY),
             fx1 - fx0,
             fy1 - fy0);

    // 2. Left 2-col halo [cx0 - dbfD - 2 .. cx0 - dbfD - 1] for y in [fy0..fy1)
    if (ctx.crossLeftDbf)
    {
      const Int dstX = static_cast<Int>(cx0 - dbfD - 2u) - winOrigX;
      const Int dstY = static_cast<Int>(fy0) - winOrigY;
      if (ctx.isLeftOfTile)
      {
        const auto& seamSao = m_saoTileSeamCols[ctx.tileCol - 1u][c];
        for (UInt gy = fy0; gy < fy1; ++gy)
        {
          std::memcpy(dstSao.row(static_cast<uint32_t>(dstY) + (gy - fy0)) + dstX,
                      seamSao.data() + static_cast<size_t>(gy) * 2u,
                      2u * sizeof(Pel));
        }
      }
      else
      {
        const auto& leftSao = m_saoLeftCols[c];
        for (UInt gy = fy0; gy < fy1; ++gy)
        {
          const UInt wy = (gy + dbfD) - cy0;
          std::memcpy(dstSao.row(static_cast<uint32_t>(dstY) + (gy - fy0)) + dstX,
                      leftSao.data() + static_cast<size_t>(wy) * 2u,
                      2u * sizeof(Pel));
        }
      }
    }

    // 3. Above 2-row halo [cy0 - dbfD - 2 .. cy0 - dbfD - 1]
    if (ctx.crossAboveDbf)
    {
      const UInt abvStartX = (ctx.isLeftOfTile || !ctx.crossLeftDbf) ? cx0 : (cx0 - dbfD);
      for (UInt ry = 0; ry < 2u; ++ry)
      {
        std::memcpy(dstSao.row(ry) + (static_cast<Int>(abvStartX) - winOrigX),
                    m_saoAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + abvStartX,
                    static_cast<size_t>(fx1 - abvStartX) * sizeof(Pel));
      }
      if (ctx.crossLeftDbf)
      {
        if (ctx.isLeftOfTile)
        {
          const UInt  seamIdx = ctx.tileCol - 1u;
          const auto& seamDbf = m_dbfTileSeamCols[seamIdx][c];
          const auto& seamSao = m_saoTileSeamCols[seamIdx][c];
          for (UInt ry = 0; ry < 2u; ++ry)
          {
            const UInt gy = (cy0 - dbfD - 2u) + ry;
            std::memcpy(dstSao.row(ry) + (static_cast<Int>(cx0 - dbfD) - winOrigX),
                        seamDbf.data() + static_cast<size_t>(gy) * dbfD,
                        static_cast<size_t>(dbfD) * sizeof(Pel));
            std::memcpy(dstSao.row(ry),
                        seamSao.data() + static_cast<size_t>(gy) * 2u,
                        2u * sizeof(Pel));
          }
        }
        else
        {
          for (UInt ry = 0; ry < 2u; ++ry)
          {
            dstSao.at(0, ry) = m_saoLeftTopCorner[c][ry * 2u + 0u];
            dstSao.at(1, ry) = m_saoLeftTopCorner[c][ry * 2u + 1u];
          }
        }
      }
    }

    if (ctx.crossAboveRightDbf && (!ctx.deferRightDbf || m_deferredBlCorner[ctx.cx].valid))
    {
      const UInt hCol    = saoD + 1u;
      const Int  dstX    = static_cast<Int>(cx0 + cw) - winOrigX;
      const UInt availX  = (cx0 + cw + 1u < picCompW) ? 2u : 1u;
      const Pel* srcBase = m_saoAboveRightCol[c].data() + static_cast<size_t>(ctx.cx) * hCol * 2u;
      for (UInt k = 0; k < hCol; ++k)
      {
        for (UInt dx = 0; dx < availX; ++dx)
        {
          dstSao.at(static_cast<uint32_t>(dstX) + dx, k) = srcBase[k * 2u + dx];
        }
      }
    }

    // Save buffers for next CTUs before returning
    if (ctx.deferRightDbf)
    {
      if (ctx.isRightOfTile)
      {
        auto& seamSao = m_saoTileSeamCols[ctx.tileCol][c];
        for (UInt gy = fy0; gy < fy1; ++gy)
        {
          const UInt wy = (gy + dbfD) - cy0;
          std::memcpy(seamSao.data() + static_cast<size_t>(gy) * 2u,
                      srcDbf.row(wy) + (cw - 2u),
                      2u * sizeof(Pel));
        }
      }
      else
      {
        if (ctx.crossAboveDbf)
        {
          const UInt cX = cx1 - dbfD - 2u;
          for (UInt ry = 0; ry < 2u; ++ry)
          {
            m_saoLeftTopCorner[c][ry * 2u + 0u] = m_saoAboveRows[c][static_cast<size_t>(ry) * picCompW + cX];
            m_saoLeftTopCorner[c][ry * 2u + 1u] = m_saoAboveRows[c][static_cast<size_t>(ry) * picCompW + cX + 1u];
          }
        }
        auto& leftSao = m_saoLeftCols[c];
        for (UInt gy = fy0; gy < fy1; ++gy)
        {
          const UInt wy = (gy + dbfD) - cy0;
          std::memcpy(leftSao.data() + static_cast<size_t>(wy) * 2u,
                      srcDbf.row(wy) + (cw - 2u),
                      2u * sizeof(Pel));
        }
      }
    }

    if (ctx.deferBelowDbf)
    {
      const UInt saveX0    = (ctx.isLeftOfTile || !ctx.crossLeftDbf) ? cx0 : (cx0 - dbfD);
      const UInt saveW     = fx1 - saveX0;
      const UInt srcOffX   = (saveX0 - cx0) + dbfD;
      const UInt srcStartY = ch - 2u;
      for (UInt ry = 0; ry < 2u; ++ry)
      {
        std::memcpy(m_saoAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + saveX0,
                    srcDbf.row(srcStartY + ry) + srcOffX,
                    static_cast<size_t>(saveW) * sizeof(Pel));
      }
    }
    else if (ctx.crossBelowLeftDbf)
    {
      const UInt srcStartY = ch - 2u;
      for (UInt ry = 0; ry < 2u; ++ry)
      {
        std::memcpy(m_saoAboveRows[c].data() + static_cast<size_t>(ry) * picCompW + (cx0 - dbfD),
                    srcDbf.row(srcStartY + ry),
                    static_cast<size_t>(dbfD) * sizeof(Pel));
      }
      const UInt hCol    = saoD + 1u;
      const UInt copyX   = std::min<UInt>(2u, cw);
      Pel*       dstBase = m_saoAboveRightCol[c].data() + static_cast<size_t>(ctx.cx - 1u) * hCol * 2u;
      for (UInt k = 0; k < hCol; ++k)
      {
        for (UInt dx = 0; dx < copyX; ++dx)
        {
          dstBase[k * 2u + dx] = srcDbf.at(dbfD + dx, ch - 2u + k);
        }
      }
    }

    saoWin[c] = dstSao;
  }

  const UInt tlRs   = (ctx.crossLeftDbf && ctx.crossAboveDbf) ? (ctx.ctuRsAddr - m_widthInCtus - 1u) : 0u;
  const UInt tRs    = ctx.crossAboveDbf ? (ctx.ctuRsAddr - m_widthInCtus) : 0u;
  const UInt lRs    = ctx.crossLeftDbf ? (ctx.ctuRsAddr - 1u) : 0u;
  const bool emitTl = ctx.crossLeftDbf && ctx.crossAboveDbf &&
                      crossesLoopFilterBoundary(pic, tlRs, tRs) &&
                      crossesLoopFilterBoundary(pic, tlRs, lRs);

  const SaoBoundaryAvail curAvail = m_cfg.useSAO ? pic.deriveLoopFilterBoundaryAvail(static_cast<Int>(ctx.ctuRsAddr)) : SaoBoundaryAvail{};
  const SaoBoundaryAvail tAvail   = (m_cfg.useSAO && ctx.crossAboveDbf) ? pic.deriveLoopFilterBoundaryAvail(static_cast<Int>(tRs)) : SaoBoundaryAvail{};
  const SaoBoundaryAvail lAvail   = (m_cfg.useSAO && ctx.crossLeftDbf) ? pic.deriveLoopFilterBoundaryAvail(static_cast<Int>(lRs)) : SaoBoundaryAvail{};
  const SaoBoundaryAvail tlAvail  = (m_cfg.useSAO && emitTl) ? pic.deriveLoopFilterBoundaryAvail(static_cast<Int>(tlRs)) : SaoBoundaryAvail{};

  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        saoD     = (c == COMPONENT_Y) ? 5u : 3u;
    const UInt        compCx0  = ctx.ctuX0 >> csx;
    const UInt        compCy0  = ctx.ctuY0 >> csy;
    const UInt        compCw   = ctx.ctuW >> csx;
    const UInt        compCh   = ctx.ctuH >> csy;
    const UInt        compCtuW = m_sps.ctuWidth >> csx;
    const UInt        compCtuH = m_sps.ctuHeight >> csy;

    const UInt sx0     = ctx.crossLeftDbf ? (compCx0 - saoD) : compCx0;
    const UInt sx1     = ctx.crossRightDbf ? (compCx0 + compCw - saoD) : (compCx0 + compCw);
    const UInt sy0     = ctx.crossAboveDbf ? (compCy0 - saoD) : compCy0;
    const UInt sy1     = ctx.crossBelowDbf ? (compCy0 + compCh - saoD) : (compCy0 + compCh);
    const UInt sy1Left = (ctx.crossBelowDbf || ctx.crossBelowLeftDbf) ? (compCy0 + compCh - saoD) : (compCy0 + compCh);

    const Int midX     = static_cast<Int>(compCx0);
    const Int midY     = static_cast<Int>(compCy0);
    PelBuf    dstPlane = outRecPic.recBuf(comp);

    const Area tlSub(static_cast<Int>(sx0), static_cast<Int>(sy0), compCx0 - sx0, compCy0 - sy0);
    const Area tSub(midX, static_cast<Int>(sy0), sx1 - compCx0, compCy0 - sy0);
    const Area lSub(static_cast<Int>(sx0), midY, compCx0 - sx0, sy1Left - compCy0);
    const Area curSub(midX, midY, sx1 - compCx0, sy1 - compCy0);

    if (m_cfg.useSAO)
    {
      const Int bitDepth = curSlice.sps.bitDepths.recon[toChannelType(comp)];
      if (emitTl)
      {
        const Area         tlCtu(midX - static_cast<Int>(compCtuW), midY - static_cast<Int>(compCtuH), compCtuW, compCtuH);
        const SAOBlkParam& tlParam = ctx.isLeftOfTile ? m_saoTileSeamReconParam[ctx.tileCol - 1u][ctx.cy - 1u] : m_saoAboveLeftReconParam;
        applySaoSubRectComp(bitDepth, tlParam[comp], tlAvail, saoWin[c], saoWinOrig[c], dstPlane, tlCtu, tlSub);
      }
      if (ctx.crossAboveDbf)
      {
        const Area tCtu(midX, midY - static_cast<Int>(compCtuH), compCw, compCtuH);
        applySaoSubRectComp(bitDepth, m_saoAboveReconParam[ctx.cx][comp], tAvail, saoWin[c], saoWinOrig[c], dstPlane, tCtu, tSub);
      }
      if (ctx.crossLeftDbf)
      {
        const Area         lCtu(midX - static_cast<Int>(compCtuW), midY, compCtuW, compCh);
        const SAOBlkParam& lParam = ctx.isLeftOfTile ? m_saoTileSeamReconParam[ctx.tileCol - 1u][ctx.cy] : m_saoLeftReconParam;
        applySaoSubRectComp(bitDepth, lParam[comp], lAvail, saoWin[c], saoWinOrig[c], dstPlane, lCtu, lSub);
      }
      {
        const Area curCtu(midX, midY, compCw, compCh);
        applySaoSubRectComp(bitDepth, curReconSao[comp], curAvail, saoWin[c], saoWinOrig[c], dstPlane, curCtu, curSub);
      }
    }
    else if ((!emitTl && ctx.crossLeftDbf && ctx.crossAboveDbf) || sy1Left != sy1)
    {
      if (emitTl && !tlSub.empty())
      {
        const Position srcPos(tlSub.x - saoWinOrig[c].x, tlSub.y - saoWinOrig[c].y);
        copyRect(saoWin[c], srcPos, dstPlane, tlSub.pos(), tlSub.width, tlSub.height);
      }
      if (ctx.crossAboveDbf && !tSub.empty())
      {
        const Position srcPos(tSub.x - saoWinOrig[c].x, tSub.y - saoWinOrig[c].y);
        copyRect(saoWin[c], srcPos, dstPlane, tSub.pos(), tSub.width, tSub.height);
      }
      if (ctx.crossLeftDbf && !lSub.empty())
      {
        const Position srcPos(lSub.x - saoWinOrig[c].x, lSub.y - saoWinOrig[c].y);
        copyRect(saoWin[c], srcPos, dstPlane, lSub.pos(), lSub.width, lSub.height);
      }
      if (!curSub.empty())
      {
        const Position srcPos(curSub.x - saoWinOrig[c].x, curSub.y - saoWinOrig[c].y);
        copyRect(saoWin[c], srcPos, dstPlane, curSub.pos(), curSub.width, curSub.height);
      }
    }
    else
    {
      const Position srcPos(static_cast<Int>(sx0) - saoWinOrig[c].x, static_cast<Int>(sy0) - saoWinOrig[c].y);
      copyRect(saoWin[c], srcPos, dstPlane, Position(static_cast<Int>(sx0), static_cast<Int>(sy0)), sx1 - sx0, sy1 - sy0);
    }
  }

  if (m_cfg.useSAO)
  {
    const DeferredCornerSao& pendingBl = m_deferredBlCorner[ctx.cx];
    if (pendingBl.valid &&
        pendingBl.ctuLumaArea.x == static_cast<Int>(ctx.ctuX0 + ctx.ctuW) &&
        pendingBl.ctuLumaArea.y + static_cast<Int>(pendingBl.ctuLumaArea.height) == static_cast<Int>(ctx.ctuY0))
    {
      for (UInt c = 0; c < numComps; ++c)
      {
        const ComponentID comp         = ComponentID(c);
        const UInt        saoD         = (c == COMPONENT_Y) ? 5u : 3u;
        const Int         bitDepth     = curSlice.sps.bitDepths.recon[toChannelType(comp)];
        const Area        rightCtuComp = lumaToComponent420(pendingBl.ctuLumaArea, comp);
        const Int         rightX       = rightCtuComp.x;
        const Int         stripY0      = rightCtuComp.y + static_cast<Int>(rightCtuComp.height) - static_cast<Int>(saoD);
        const Area        stripSub(rightX, stripY0, 1u, saoD);
        applySaoSubRectComp(bitDepth,
                            pendingBl.saoParam[comp],
                            pendingBl.avail,
                            saoWin[c],
                            saoWinOrig[c],
                            outRecPic.recBuf(comp),
                            rightCtuComp,
                            stripSub);
      }
      m_deferredBlCorner[ctx.cx].valid = false;
    }

    if (!ctx.deferBelowDbf && ctx.crossBelowLeftDbf)
    {
      DeferredCornerSao& nextPending = m_deferredBlCorner[ctx.cx - 1u];
      nextPending.valid              = true;
      nextPending.saoParam           = curReconSao;
      nextPending.avail              = curAvail;
      nextPending.ctuLumaArea        = ctx.clippedCtu;
    }

    // Advance SAO parameter line buffers
    m_saoAboveLeftReconParam     = m_saoAboveReconParam[ctx.cx];
    m_saoAboveReconParam[ctx.cx] = curReconSao;
    m_saoLeftReconParam          = curReconSao;
    if (ctx.isRightOfTile && m_crossTileSeam)
    {
      m_saoTileSeamReconParam[ctx.tileCol][ctx.cy] = curReconSao;
    }
  }
}

void CtuStreamPipeline::encodeFrame(Picture&                                      pic,
                                    const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                                    FlatEncCu&                                    flatEncCu,
                                    EncSlice&                                     encSlice,
                                    BinEncoder&                                   binEncoder,
                                    const StaticRateTable&                        rateTable,
                                    std::vector<NalUnitPacket>&                   outAccessUnit,
                                    Picture&                                      outRecPic,
                                    std::size_t&                                  outTotalBinsInNalUnits,
                                    std::size_t&                                  outTotalBytesInVclNalUnits)
{
  assert(m_initialized);
  resetFrameLineBuffers();

  outRecPic.prepareReconOutputFrom(pic);

  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  Bool       sliceSaoEnabled[MAX_NUM_COMPONENT]{};
  for (UInt c = 0; c < numComps; ++c)
  {
    sliceSaoEnabled[c] = m_cfg.useSAO ? 1 : 0;
  }
  for (Slice& s : pic.slices)
  {
    s.setSaoEnabledFlag(CHANNEL_TYPE_LUMA, m_cfg.useSAO);
    s.setSaoEnabledFlag(CHANNEL_TYPE_CHROMA, m_cfg.useSAO);
  }

  outTotalBinsInNalUnits    = 0u;
  outTotalBytesInVclNalUnits = 0u;

  for (size_t sIdx = 0; sIdx < pic.slices.size(); ++sIdx)
  {
    for (OutputBitstream& sb : m_substreams)
    {
      sb.clear();
    }

    Slice&         curSlice = pic.slice(sIdx);
    const Int      sliceQp  = curSlice.sliceQp;
    const Int      qpcCb    = getScaledChromaQP(sliceQp + curSlice.pps.chromaQpOffset[COMPONENT_Cb], pic.chromaFormat);
    const Int      qpcCr    = getScaledChromaQP(sliceQp + curSlice.pps.chromaQpOffset[COMPONENT_Cr], pic.chromaFormat);
    const int64_t  lambdaYQ16 = static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(sliceQp));
    const std::array<int64_t, 2> lambdaChromaQ16 = {
      static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(qpcCb)),
      static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(qpcCr)),
    };
    const std::array<uint32_t, 2> chromaWeightQ12 = {
      FixedPointRdCost::chromaWeightForQpcQ12(sliceQp, qpcCb),
      FixedPointRdCost::chromaWeightForQpcQ12(sliceQp, qpcCr),
    };

    curSlice.substreamSizes.reserve(m_substreams.size());
    encSlice.beginSliceEncode(pic, sIdx, binEncoder);

    const UInt startTs = curSlice.sliceSegmentCurStartCtuTsAddr;
    const UInt endTs   = curSlice.sliceSegmentCurEndCtuTsAddr;

    for (UInt ctuTsAddr = startTs; ctuTsAddr < endTs; ++ctuTsAddr)
    {
      const CtuContext ctx = makeCtuContext(pic, ctuTsAddr);
      runStage1Intra(pic, curSlice, ctx, orgFrame, flatEncCu);
      runStage2Deblocking(pic, curSlice, ctx, flatEncCu);

      SAOBlkParam curCodedSao;
      SAOBlkParam curReconSao;
      runStage3SaoDecisionAndCabac(pic,
                                   curSlice,
                                   ctuTsAddr,
                                   ctx,
                                   flatEncCu,
                                   encSlice,
                                   binEncoder,
                                   rateTable,
                                   sliceSaoEnabled,
                                   lambdaYQ16,
                                   lambdaChromaQ16,
                                   chromaWeightQ12,
                                   curCodedSao,
                                   curReconSao);
      runStage4SaoRecon(pic, curSlice, ctx, curReconSao, outRecPic);
    }

    UInt numBinsCoded = 0u;
    encSlice.finishSliceEncode(curSlice, binEncoder, numBinsCoded);
    outTotalBinsInNalUnits += numBinsCoded;

    m_sliceBs.clear();
    VLCWriter vlc(&m_sliceBs);
    vlc.codeSliceHeader(curSlice);
    vlc.writeByteAlignment();

    const UInt   firstSubstream      = pic.substreamForCtuAddr(curSlice.sliceSegmentCurStartCtuTsAddr, false, curSlice);
    const size_t numSubstreamsToCode = curSlice.substreamSizes.size() + 1u;
    for (size_t i = 0; i < numSubstreamsToCode; ++i)
    {
      const OutputBitstream& sub = m_substreams[static_cast<size_t>(firstSubstream) + i];
      m_sliceBs.appendBytes(sub.getFIFO().data(), sub.getByteStreamLength());
    }

#ifndef NDEBUG
    for (size_t s = 0u; s < m_substreams.size(); ++s)
    {
      assert(m_substreams[s].getFIFO().capacity() == m_reservedSubstreamCaps[s]);
    }
    assert(m_sliceBs.getFIFO().capacity() == m_reservedSliceBsCap);
#endif

    NalUnitPacket slicePkt = writeNaluContent(curSlice.nalUnitType, m_sliceBs.getByteStream(), curSlice.tLayer, 0u);
    outTotalBytesInVclNalUnits += slicePkt.nalUnitData.size();
    outAccessUnit.push_back(std::move(slicePkt));
  }

  outRecPic.slices      = pic.slices;
  outRecPic.ctuSliceIdx = pic.ctuSliceIdx;
}
