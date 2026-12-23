/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "FlatEncCu.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/Quant.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"
#include "CommonLib/Slice.h"
#include "CommonLib/TrQuant.h"
#include "CommonLib/UnitTools.h"
#include "StaticRateEstimator.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

namespace
{

struct PuLeafFlags
{
  bool cbf           = false;
  bool transformSkip = false;
};

struct ChromaNodeFlags
{
  bool cbPresent = false;
  bool cbCbf     = false;
  bool cbTs      = false;
  bool crPresent = false;
  bool crCbf     = false;
  bool crTs      = false;
};

void computeResidual(CPelBuf orig, CPelBuf pred, PelBuf resi, Int bitDepth)
{
  for (UInt y = 0; y < resi.height; ++y)
  {
    const Pel* origRow = orig.row(y);
    const Pel* predRow = pred.row(y);
    Pel*       resiRow = resi.row(y);
    for (UInt x = 0; x < resi.width; ++x)
    {
      if (bitDepth == 8)
      {
        assert(origRow[x] >= 0 && origRow[x] <= 255);
        assert(predRow[x] >= 0 && predRow[x] <= 255);
      }
      const Pel diff = origRow[x] - predRow[x];
      if (bitDepth == 8)
      {
        assert(diff >= -255 && diff <= 255);
      }
      resiRow[x] = diff;
    }
  }
  (void)bitDepth;
}

void zeroTuBlock(CoeffBuf coeffs, PelBuf resi)
{
  for (UInt y = 0; y < coeffs.height; ++y)
  {
    std::memset(coeffs.row(y), 0, sizeof(TCoeff) * coeffs.width);
  }
  for (UInt y = 0; y < resi.height; ++y)
  {
    std::memset(resi.row(y), 0, sizeof(Pel) * resi.width);
  }
}

void reconstructTuBlock(CPelBuf pred, CPelBuf resi, PelBuf reco, PelBuf recPic, Int bitDepth)
{
  for (UInt y = 0; y < reco.height; ++y)
  {
    const Pel* predRow   = pred.row(y);
    const Pel* resiRow   = resi.row(y);
    Pel*       recoRow   = reco.row(y);
    Pel*       recPicRow = recPic.row(y);
    for (UInt x = 0; x < reco.width; ++x)
    {
      const Pel sample = Pel(ClipBD<Int>(Int(predRow[x]) + Int(resiRow[x]), bitDepth));
      if (bitDepth == 8)
      {
        assert(sample >= 0 && sample <= 255);
      }
      recoRow[x]   = sample;
      recPicRow[x] = sample;
    }
  }
}

void assertQuantizedLevelRange(const TCoeff* coeffs, size_t count)
{
  for (size_t i = 0; i < count; ++i)
  {
    assert(coeffs[i] >= -32768 && coeffs[i] <= 32767);
  }
  (void)coeffs;
  (void)count;
}

void updateCandList(UInt mode, uint64_t cost, UInt fastCandNum, UInt* candModeList, uint64_t* candCostList)
{
  UInt shift = 0;
  while (shift < fastCandNum && cost < candCostList[fastCandNum - 1u - shift])
  {
    ++shift;
  }
  if (shift != 0)
  {
    for (UInt i = 1; i < shift; ++i)
    {
      candModeList[fastCandNum - i] = candModeList[fastCandNum - 1u - i];
      candCostList[fastCandNum - i] = candCostList[fastCandNum - 1u - i];
    }
    candModeList[fastCandNum - shift] = mode;
    candCostList[fastCandNum - shift] = cost;
  }
}

Int getRmdCandidateCount(UInt puWidth)
{
  return (puWidth == 8u) ? 3 : 2;
}

// Depth-0 global/local edge thresholds based on Min & Cheung (IEEE TCSVT 2015), Section II.D.
// kGlobalEdgeThreshDepth0 passes through (22, 448), (27, 704), (32, 832), (37, 1216) via integer linear steps.
constexpr std::array<int32_t, 52> buildGlobalEdgeThreshDepth0()
{
  std::array<int32_t, 52> t{};
  for (int qp = 0; qp < 52; ++qp)
  {
    int32_t v = 64;
    if (qp <= 22)
    {
      v = 448 - (22 - qp) * 51;
    }
    else if (qp <= 27)
    {
      v = 448 + ((qp - 22) * (704 - 448) + 2) / 5;
    }
    else if (qp <= 32)
    {
      v = 704 + ((qp - 27) * (832 - 704) + 2) / 5;
    }
    else if (qp <= 37)
    {
      v = 832 + ((qp - 32) * (1216 - 832) + 2) / 5;
    }
    else
    {
      v = 1216 + (qp - 37) * 77;
    }
    t[static_cast<size_t>(qp)] = (v < 64) ? 64 : v;
  }
  return t;
}

constexpr std::array<int32_t, 52> kGlobalEdgeThreshDepth0 = buildGlobalEdgeThreshDepth0();
constexpr int32_t                 kLocalEdgeThreshDepth0  = 5120;

int32_t roundedSignedDivPow2(int32_t sum, uint32_t shift)
{
  const int32_t half = int32_t(1) << (shift - 1u);
  if (sum >= 0)
  {
    return (sum + half) >> shift;
  }
  return -((-sum + half) >> shift);
}

void getAllowedChromaDirs(UInt lumaMode, UInt uiModeList[NUM_CHROMA_MODE])
{
  uiModeList[0] = PLANAR_IDX;
  uiModeList[1] = VER_IDX;
  uiModeList[2] = HOR_IDX;
  uiModeList[3] = DC_IDX;
  uiModeList[4] = DM_CHROMA_IDX;
  for (Int i = 0; i < NUM_CHROMA_MODE - 1; ++i)
  {
    if (lumaMode == uiModeList[i])
    {
      uiModeList[i] = 34;
      break;
    }
  }
}

void copyCuMetadataWithoutRqt(const CodingUnit& src, CodingUnit& dst)
{
  dst.cuId                = src.cuId;
  dst.ctuRsAddr           = src.ctuRsAddr;
  dst.sliceStartCtuTsAddr = src.sliceStartCtuTsAddr;
  dst.tileIdx             = src.tileIdx;
  dst.lumaArea            = src.lumaArea;
  dst.cuDepth             = src.cuDepth;
  dst.partSize            = src.partSize;
  dst.qp                  = src.qp;
  dst.chromaIntraMode     = src.chromaIntraMode;
  dst.numPUs              = src.numPUs;
  dst.pus                 = src.pus;
}

} // namespace

FlatEncCu::FlatEncCu(TrQuant&               trQuant,
                     const StaticRateTable& rateTable,
                     bool                   enableAllZeroEarlyStop,
                     FastRmdMode            fastRmdMode)
  : m_trQuant(trQuant)
  , m_rateTable(rateTable)
  , m_enableAllZeroEarlyStop(enableAllZeroEarlyStop)
  , m_fastRmdMode(fastRmdMode)
{
  m_ctuOrig.lumaWidth = MAX_CU_SIZE;
  for (uint32_t d = 0; d < kMaxCuDepth; ++d)
  {
    const uint32_t w        = MAX_CU_SIZE >> d;
    m_recPoolA[d].lumaWidth = w;
    m_recPoolB[d].lumaWidth = w;
    m_bestRec[d]            = &m_recPoolA[d];
    m_tempRec[d]            = &m_recPoolB[d];
    m_bestCoeff[d]          = &m_coeffPoolA[d];
    m_splitCoeff[d]         = &m_coeffPoolB[d];
  }
  m_trialCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
  m_puEstCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
  m_publishCu.rqt.nodes.reserve(kMaxRqtNodesPerCtu);
}

void FlatEncCu::precomputeCtuEdgeMaps(const Picture& pic, const Area& ctuArea)
{
  const Area clipped = ctuArea.clipTo(static_cast<uint32_t>(pic.picWidth), static_cast<uint32_t>(pic.picHeight));
  m_ctuClipW         = clipped.width;
  m_ctuClipH         = clipped.height;
  if (m_ctuClipW == 0u || m_ctuClipH == 0u)
  {
    return;
  }

  const CPelBuf orgY = m_ctuOrig.planeBuf(COMPONENT_Y);
  for (uint32_t y = 0; y < m_ctuClipH; ++y)
  {
    const Pel* srcRow = orgY.row(y);
    Pel*       dstRow = m_ctuOrigY.data() + y * MAX_CU_SIZE;
    std::memcpy(dstRow, srcRow, static_cast<size_t>(m_ctuClipW) * sizeof(Pel));
  }

  computeCtuEdgeMaps(m_ctuClipW, m_ctuClipH);
}

void FlatEncCu::computeCtuEdgeMaps(uint32_t clipW, uint32_t clipH)
{
  for (uint32_t y = 0; y < clipH; ++y)
  {
    const uint32_t ym = (y > 0u) ? (y - 1u) : 0u;
    const uint32_t yp = (y + 1u < clipH) ? (y + 1u) : (clipH - 1u);
    const Pel*     rm = m_ctuOrigY.data() + ym * MAX_CU_SIZE;
    const Pel*     rc = m_ctuOrigY.data() + y * MAX_CU_SIZE;
    const Pel*     rp = m_ctuOrigY.data() + yp * MAX_CU_SIZE;
    const uint32_t ro = y * MAX_CU_SIZE;

    for (uint32_t x = 0; x < clipW; ++x)
    {
      const uint32_t xm  = (x > 0u) ? (x - 1u) : 0u;
      const uint32_t xp  = (x + 1u < clipW) ? (x + 1u) : (clipW - 1u);
      const size_t   idx = ro + x;

      m_ctuLocalEdge[0][idx] = static_cast<int16_t>(rc[xm] - rc[xp]);
      m_ctuLocalEdge[1][idx] = static_cast<int16_t>(rm[x] - rp[x]);
      m_ctuLocalEdge[2][idx] = static_cast<int16_t>(rm[xm] - rp[xp]);
      m_ctuLocalEdge[3][idx] = static_cast<int16_t>(rm[xp] - rp[xm]);
    }
  }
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

PelBuf FlatEncCu::streamCanvasBuf(ComponentID comp)
{
  if (comp == COMPONENT_Y)
  {
    return PelBuf(m_ctuRecCanvasY.data(), static_cast<ptrdiff_t>(kStreamCanvasW_Y), kStreamCanvasW_Y, kStreamCanvasH_Y);
  }
  Pel* p = (comp == COMPONENT_Cb) ? m_ctuRecCanvasCb.data() : m_ctuRecCanvasCr.data();
  return PelBuf(p, static_cast<ptrdiff_t>(kStreamCanvasW_C), kStreamCanvasW_C, kStreamCanvasH_C);
}

CPelBuf FlatEncCu::streamCanvasBuf(ComponentID comp) const
{
  if (comp == COMPONENT_Y)
  {
    return CPelBuf(m_ctuRecCanvasY.data(), static_cast<ptrdiff_t>(kStreamCanvasW_Y), kStreamCanvasW_Y, kStreamCanvasH_Y);
  }
  const Pel* p = (comp == COMPONENT_Cb) ? m_ctuRecCanvasCb.data() : m_ctuRecCanvasCr.data();
  return CPelBuf(p, static_cast<ptrdiff_t>(kStreamCanvasW_C), kStreamCanvasW_C, kStreamCanvasH_C);
}

void FlatEncCu::loadStreamCanvasRefs(const Picture&         pic,
                                     const Position&        ctuOrig,
                                     const IntraStreamRefs& refs)
{
  const UInt numComps = getNumberValidComponents(pic.chromaFormat);
  for (UInt c = 0; c < numComps; ++c)
  {
    const ComponentID comp     = ComponentID(c);
    const UInt        csx      = getComponentScaleX(comp, pic.chromaFormat);
    const UInt        csy      = getComponentScaleY(comp, pic.chromaFormat);
    const UInt        compW    = pic.slice(0).sps.ctuWidth >> csx;
    const UInt        compH    = pic.slice(0).sps.ctuHeight >> csy;
    const UInt        picCompW = static_cast<UInt>(pic.picWidth) >> csx;
    const UInt        picCompH = static_cast<UInt>(pic.picHeight) >> csy;
    const UInt        cx0      = static_cast<UInt>(ctuOrig.x) >> csx;
    const UInt        cy0      = static_cast<UInt>(ctuOrig.y) >> csy;

    PelBuf canvas = streamCanvasBuf(comp);
    std::memset(canvas.row(0), 0, static_cast<size_t>(canvas.width) * sizeof(Pel));
    for (UInt y = 1; y < canvas.height; ++y)
    {
      canvas.at(0, y) = 0;
    }

    if (refs.aboveRow[c] != nullptr && cy0 > 0u)
    {
      canvas.at(0, 0) = (cx0 > 0u) ? refs.aboveLeft[c] : Pel(0);
      const UInt availX = std::min<UInt>(2u * compW, picCompW - cx0);
      std::memcpy(canvas.row(0) + 1, refs.aboveRow[c] + cx0, static_cast<size_t>(availX) * sizeof(Pel));
    }

    if (refs.leftCol[c] != nullptr && cx0 > 0u)
    {
      const UInt availY = std::min<UInt>(compH, picCompH - cy0);
      for (UInt ly = 0; ly < availY; ++ly)
      {
        canvas.at(0, ly + 1u) = refs.leftCol[c][ly];
      }
    }
  }
}

PelBuf FlatEncCu::targetRecSubBuf(Picture& pic, ComponentID compID, const Area& frameCompArea)
{
  const UInt csx = getComponentScaleX(compID, pic.chromaFormat);
  const UInt csy = getComponentScaleY(compID, pic.chromaFormat);
  return streamCanvasBuf(compID).subBuf(
    static_cast<uint32_t>(frameCompArea.x - (m_streamCtuOrig.x >> csx) + 1),
    static_cast<uint32_t>(frameCompArea.y - (m_streamCtuOrig.y >> csy) + 1),
    frameCompArea.width,
    frameCompArea.height);
}

CPelBuf FlatEncCu::targetRecBuf(const Picture& pic, ComponentID compID, Position compOrigin, Position& outOrigin) const
{
  const UInt csx = getComponentScaleX(compID, pic.chromaFormat);
  const UInt csy = getComponentScaleY(compID, pic.chromaFormat);
  outOrigin      = Position(compOrigin.x - (m_streamCtuOrig.x >> csx) + 1,
                            compOrigin.y - (m_streamCtuOrig.y >> csy) + 1);
  return streamCanvasBuf(compID);
}

void FlatEncCu::computeBlockEdgeMetrics(uint32_t lx,
                                         uint32_t ly,
                                         uint32_t blockSize,
                                         uint32_t log2BlockSize,
                                         int32_t  outG[4],
                                         int32_t  outL[4],
                                         int32_t& outSubGMaxH,
                                         int32_t& outSubGMaxV,
                                         bool     computeSubStrips) const
{
  const uint32_t shift = 2u * log2BlockSize;
  const uint32_t half  = blockSize >> 1;
  const uint32_t quart = blockSize >> 2;

  int32_t sumY    = 0;
  int32_t sumF[4] = {};
  for (uint32_t ry = 0; ry < blockSize; ++ry)
  {
    const uint32_t ro     = (ly + ry) * MAX_CU_SIZE + lx;
    const Pel*     yRow   = m_ctuOrigY.data() + ro;
    const int16_t* f0Row  = m_ctuLocalEdge[0].data() + ro;
    const int16_t* f1Row  = m_ctuLocalEdge[1].data() + ro;
    const int16_t* f2Row  = m_ctuLocalEdge[2].data() + ro;
    const int16_t* f3Row  = m_ctuLocalEdge[3].data() + ro;
    for (uint32_t rx = 0; rx < blockSize; ++rx)
    {
      sumY += yRow[rx];
      sumF[0] += f0Row[rx];
      sumF[1] += f1Row[rx];
      sumF[2] += f2Row[rx];
      sumF[3] += f3Row[rx];
    }
  }

  const int32_t meanY = roundedSignedDivPow2(sumY, shift);
  int32_t       meanF[4]{};
  for (int d = 0; d < 4; ++d)
  {
    meanF[d] = roundedSignedDivPow2(sumF[d], shift);
  }

  int32_t gSigned[4]{};
  int32_t lAccum[4]{};
  int32_t stripH[4]{};
  int32_t stripV[4]{};

  for (uint32_t ry = 0; ry < blockSize; ++ry)
  {
    const uint32_t ro    = (ly + ry) * MAX_CU_SIZE + lx;
    const Pel*     yRow  = m_ctuOrigY.data() + ro;
    const int16_t* f0Row = m_ctuLocalEdge[0].data() + ro;
    const int16_t* f1Row = m_ctuLocalEdge[1].data() + ro;
    const int16_t* f2Row = m_ctuLocalEdge[2].data() + ro;
    const int16_t* f3Row = m_ctuLocalEdge[3].data() + ro;

    const int32_t  sV     = (ry < half) ? 1 : -1;
    const uint32_t bandH  = computeSubStrips ? (ry / quart) : 0u;

    for (uint32_t rx = 0; rx < blockSize; ++rx)
    {
      const int32_t devY = std::abs(int32_t(yRow[rx]) - meanY);
      const int32_t sH   = (rx < half) ? 1 : -1;

      gSigned[0] += sH * devY;
      gSigned[1] += sV * devY;
      if (rx < ry)
      {
        gSigned[2] += devY;
      }
      else if (rx > ry)
      {
        gSigned[2] -= devY;
      }
      if (rx + ry < blockSize - 1u)
      {
        gSigned[3] += devY;
      }
      else if (rx + ry > blockSize - 1u)
      {
        gSigned[3] -= devY;
      }

      if (computeSubStrips)
      {
        stripH[bandH] += sH * devY;
        stripV[rx / quart] += sV * devY;
      }

      lAccum[0] += std::abs(int32_t(f0Row[rx]) - meanF[0]);
      lAccum[1] += std::abs(int32_t(f1Row[rx]) - meanF[1]);
      lAccum[2] += std::abs(int32_t(f2Row[rx]) - meanF[2]);
      lAccum[3] += std::abs(int32_t(f3Row[rx]) - meanF[3]);
    }
  }

  for (int d = 0; d < 4; ++d)
  {
    outG[d] = std::abs(gSigned[d]);
    outL[d] = lAccum[d];
  }

  outSubGMaxH = 0;
  outSubGMaxV = 0;
  if (computeSubStrips)
  {
    for (int k = 0; k < 4; ++k)
    {
      outSubGMaxH = std::max(outSubGMaxH, std::abs(stripH[k]));
      outSubGMaxV = std::max(outSubGMaxV, std::abs(stripV[k]));
    }
  }
}

// Returns true when global/local source-luma edge homogeneity justifies skipping split (Min & Cheung, IEEE TCSVT 2015).
bool FlatEncCu::shouldSkipCuSplitByEdgeLocal(uint32_t lx,
                                             uint32_t ly,
                                             uint32_t blockSize,
                                             uint32_t depth,
                                             Int      qp) const
{
  if (blockSize < 8u)
  {
    return false;
  }

  const uint32_t log2N     = static_cast<uint32_t>(g_aucConvertToBit[blockSize]) + 2u;
  const uint32_t subSize   = blockSize >> 1;
  const uint32_t log2Sub   = log2N - 1u;
  const Int      clampedQp = std::max<Int>(0, std::min<Int>(51, qp));
  const int32_t  thG       = kGlobalEdgeThreshDepth0[static_cast<size_t>(clampedQp)] >> depth;
  const int32_t  thL       = kLocalEdgeThreshDepth0 >> (2u * depth);
  const int32_t  thG4      = thG >> 2;
  const int32_t  thL4      = thL >> 2;

  int32_t g[4]{};
  int32_t l[4]{};
  int32_t subGMaxH = 0;
  int32_t subGMaxV = 0;
  computeBlockEdgeMetrics(lx, ly, blockSize, log2N, g, l, subGMaxH, subGMaxV, true);

  int32_t maxGs[4] = {};
  int32_t maxLs[4] = {};
  for (uint32_t q = 0; q < 4u; ++q)
  {
    const uint32_t sx = lx + ((q & 1u) * subSize);
    const uint32_t sy = ly + ((q >> 1u) * subSize);
    int32_t        sg[4]{};
    int32_t        sl[4]{};
    int32_t        dummyH = 0;
    int32_t        dummyV = 0;
    computeBlockEdgeMetrics(sx, sy, subSize, log2Sub, sg, sl, dummyH, dummyV, false);
    for (int d = 0; d < 4; ++d)
    {
      maxGs[d] = std::max(maxGs[d], sg[d]);
      maxLs[d] = std::max(maxLs[d], sl[d]);
    }
  }

  for (int d = 0; d < 4; ++d)
  {
    if (g[d] <= thG && l[d] <= thL && maxGs[d] <= thG4 && maxLs[d] <= thL4)
    {
      if ((d == 0 && subGMaxH <= thG4) || (d == 1 && subGMaxV <= thG4) || d >= 2)
      {
        return true;
      }
    }
  }
  return false;
}

void FlatEncCu::addSplitFlagFracBits(const Picture& pic,
                                      const Slice&   slice,
                                      const Area&    cuArea,
                                      uint32_t       depth,
                                      bool           splitFlag,
                                      uint64_t&      totalFracBits)
{
  const UInt maxDiff = slice.sps.log2DiffMaxMinCodingBlockSize;
  if (depth < maxDiff)
  {
    const UInt ctuRsAddr = (static_cast<UInt>(cuArea.y) / pic.ctuHeight) * pic.widthInCtus +
                           (static_cast<UInt>(cuArea.x) / pic.ctuWidth);
    const UInt ctx = querySplitFlagContext(pic.pcs,
                                           cuArea.pos(),
                                           static_cast<uint8_t>(depth),
                                           slice.sliceCurStartCtuTsAddr,
                                           pic.tileIdxMap[ctuRsAddr]);
    totalFracBits += StaticRateEstimator::estimateSplitFlagFracBits(m_rateTable, splitFlag, ctx);
  }
}

void FlatEncCu::initIntraPattern(const Picture&    pic,
                                  const Slice&      slice,
                                  ComponentID       compID,
                                  const Area&       tbLumaArea,
                                  UInt              ctuRsAddr,
                                  Bool              bFilterRefSamples,
                                  const CodingUnit& activeCandCU)
{
  const ChannelType chType     = toChannelType(compID);
  const UInt        scaleX     = getComponentScaleX(compID, pic.chromaFormat);
  const UInt        scaleY     = getComponentScaleY(compID, pic.chromaFormat);
  const UInt        compWidth  = tbLumaArea.width >> scaleX;
  const UInt        compHeight = tbLumaArea.height >> scaleY;

  Bool bNeighborFlags[4 * MAX_NUM_PART_IDXS_IN_CTU_WIDTH + 1] = {};
  Int  numAvail                                              = 0;
  buildIntraRefAvailabilityFlags(pic.pcs, tbLumaArea, ctuRsAddr, slice.sliceCurStartCtuTsAddr,
                                 pic.tileIdxMap[ctuRsAddr], bNeighborFlags, numAvail, &activeCandCU);

  constexpr Int iBaseUnitSize = 4;
  const Int     iUnitWidth    = iBaseUnitSize >> scaleX;
  const Int     iUnitHeight   = iBaseUnitSize >> scaleY;
  const UInt    uiROIWidth    = (compWidth << 1) + 1;
  const UInt    uiROIHeight   = (compHeight << 1) + 1;
  const Int     bitDepthChan  = slice.sps.bitDepths.recon[chType];

  Position       origin;
  const CPelBuf  reconstructed = targetRecBuf(pic, compID, Position(tbLumaArea.x >> scaleX, tbLumaArea.y >> scaleY), origin);
  PelBuf         reference(m_unfilteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);

  prepareIntraReferences(reconstructed, origin, { UInt(iUnitWidth), UInt(iUnitHeight) },
                         bNeighborFlags, bitDepthChan, 0, reference);

  if (bFilterRefSamples)
  {
    PelBuf filtered(m_filteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);
    filterIntraReferences(reference, filtered, bitDepthChan,
                          isLuma(chType) && slice.sps.useStrongIntraSmoothing);
  }
}

namespace
{
constexpr uint32_t kAngleMid64[8] = { 2u, 7u, 14u, 22u, 30u, 38u, 47u, 58u };
constexpr UInt     kGradFallback[10] = { 10u, 26u, 18u, 6u, 14u, 22u, 30u, 34u, 2u, 25u };

static inline uint32_t findAngleIdx(uint32_t minor, uint32_t major)
{
  const uint32_t scaled = minor << 6;
  for (uint32_t i = 0u; i < 8u; ++i)
  {
    if (scaled < kAngleMid64[i] * major)
    {
      return i;
    }
  }
  return 8u;
}

static inline void appendUniqueMode(UInt mode, bool used[35], UInt* outModes, Int& count, Int limit)
{
  if (mode < 35u && !used[mode] && count < limit)
  {
    used[mode]        = true;
    outModes[count++] = mode;
  }
}

static inline uint32_t modeToRingBin(UInt mode)
{
  // HEVC angular modes 2 and 34 share the same 45-degree "/" orientation; collapse onto 32-bin ring [0..31].
  return (mode == 34u) ? 0u : (mode - 2u);
}

static inline void appendBinModes(uint32_t bin, bool used[35], UInt* outModes, Int& count, Int limit)
{
  if (bin == 0u)
  {
    appendUniqueMode(34u, used, outModes, count, limit);
    appendUniqueMode(2u, used, outModes, count, limit);
  }
  else
  {
    appendUniqueMode(bin + 2u, used, outModes, count, limit);
  }
}

// Pure geometry intra-CTU availability flags for HW-01.5 original-reference pre-analysis.
// Use the LT, RT and LB anchors in the same segment order as UnitTools.
void buildIntraCtuOrigRefAvailabilityFlags(uint32_t lx,
                                           uint32_t ly,
                                           uint32_t puWidth,
                                           uint32_t puHeight,
                                           uint32_t clipW,
                                           uint32_t clipH,
                                           Bool*    bNeighborFlagsOut)
{
  const int32_t tuWidthInUnits  = static_cast<int32_t>(puWidth >> 2u);
  const int32_t tuHeightInUnits = static_cast<int32_t>(puHeight >> 2u);
  const int32_t leftUnits       = tuHeightInUnits * 2;
  assert(tuWidthInUnits > 0 && tuHeightInUnits > 0);

  const int32_t axLT = static_cast<int32_t>(lx);
  const int32_t ayLT = static_cast<int32_t>(ly);
  const int32_t axRT = axLT + static_cast<int32_t>(puWidth) - 4;
  const int32_t ayRT = ayLT;
  const int32_t axLB = axLT;
  const int32_t ayLB = ayLT + static_cast<int32_t>(puHeight) - 4;

  auto isCellAvail = [&](int32_t cx, int32_t cy, int32_t ax, int32_t ay) -> Bool
  {
    if (cx < 0 || cy < 0 ||
        static_cast<uint32_t>(cx + 3) >= clipW ||
        static_cast<uint32_t>(cy + 3) >= clipH)
    {
      return false;
    }
    const uint32_t nbZ  = zOrderInCtu4x4(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
    const uint32_t refZ = zOrderInCtu4x4(static_cast<uint32_t>(ax), static_cast<uint32_t>(ay));
    return nbZ < refZ;
  };

  // Above-Left
  bNeighborFlagsOut[leftUnits] = isCellAvail(axLT - 4, ayLT - 4, axLT, ayLT);

  // Above
  for (int32_t k = 0; k < tuWidthInUnits; ++k)
  {
    const Bool avail = isCellAvail(axLT + k * 4, ayLT - 4, axLT, ayLT);
    bNeighborFlagsOut[leftUnits + 1 + k] = avail;
  }

  // Above-Right
  for (int32_t k = 0; k < tuWidthInUnits; ++k)
  {
    const Bool avail = isCellAvail(axRT + (k + 1) * 4, ayRT - 4, axRT, ayRT);
    bNeighborFlagsOut[leftUnits + 1 + tuWidthInUnits + k] = avail;
  }

  // Left
  for (int32_t k = 0; k < tuHeightInUnits; ++k)
  {
    const Bool avail = isCellAvail(axLT - 4, ayLT + k * 4, axLT, ayLT);
    bNeighborFlagsOut[leftUnits - 1 - k] = avail;
  }

  // Below-Left
  for (int32_t k = 0; k < tuHeightInUnits; ++k)
  {
    const Bool avail = isCellAvail(axLB - 4, ayLB + (k + 1) * 4, axLB, ayLB);
    bNeighborFlagsOut[leftUnits - 1 - tuHeightInUnits - k] = avail;
  }
}
} // namespace

void FlatEncCu::initOrigIntraPattern(uint32_t lx,
                                     uint32_t ly,
                                     uint32_t puWidth,
                                     uint32_t puHeight,
                                     uint32_t clipW,
                                     uint32_t clipH,
                                     Int      bitDepth,
                                     bool     useStrongIntraSmoothing)
{
  Bool bNeighborFlags[4 * MAX_NUM_PART_IDXS_IN_CTU_WIDTH + 1] = {};
  buildIntraCtuOrigRefAvailabilityFlags(lx, ly, puWidth, puHeight, clipW, clipH, bNeighborFlags);

  const UInt    uiROIWidth  = (puWidth << 1u) + 1u;
  const UInt    uiROIHeight = (puHeight << 1u) + 1u;
  const CPelBuf origCtuBuf(m_ctuOrigY.data(), static_cast<ptrdiff_t>(MAX_CU_SIZE), clipW, clipH);
  PelBuf        reference(m_unfilteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);
  PelBuf        filtered(m_filteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);

  prepareIntraReferences(origCtuBuf, Position(static_cast<Int>(lx), static_cast<Int>(ly)), { 4u, 4u },
                         bNeighborFlags, bitDepth, 0, reference);
  // HW-01.5-compliant intra-CTU border clamp: fills only CTU top/left border refs from m_ctuOrigY.
  if (ly == 0u)
  {
    for (uint32_t k = 0u; k < (puWidth << 1u); ++k)
    {
      const uint32_t cx       = std::min<uint32_t>(lx + k, clipW - 1u);
      reference.at(1u + k, 0) = m_ctuOrigY[cx];
    }
  }
  if (lx == 0u)
  {
    for (uint32_t k = 0u; k < (puHeight << 1u); ++k)
    {
      const uint32_t cy       = std::min<uint32_t>(ly + k, clipH - 1u);
      reference.at(0, 1u + k) = m_ctuOrigY[static_cast<size_t>(cy) * MAX_CU_SIZE];
    }
  }
  if (lx == 0u && ly == 0u)
  {
    reference.at(0, 0) = m_ctuOrigY[0];
  }
  else if (lx == 0u && ly > 0u)
  {
    reference.at(0, 0) = m_ctuOrigY[static_cast<size_t>(ly - 1u) * MAX_CU_SIZE];
  }
  else if (ly == 0u && lx > 0u)
  {
    reference.at(0, 0) = m_ctuOrigY[lx - 1u];
  }

  filterIntraReferences(reference, filtered, bitDepth, useStrongIntraSmoothing);
}

Int FlatEncCu::selectGradientAngularModes(const int16_t* edgeX,
                                          const int16_t* edgeY,
                                          uint32_t       clipW,
                                          uint32_t       clipH,
                                          const Area&    localPuArea,
                                          Int            maxAngular,
                                          UInt           outAng[35])
{
  std::array<uint32_t, 32> rawHist{};
  uint64_t                 totalMag = 0u;

  const uint32_t lx0 = static_cast<uint32_t>(localPuArea.x);
  const uint32_t ly0 = static_cast<uint32_t>(localPuArea.y);
  const uint32_t pw  = std::min<uint32_t>(localPuArea.width, (lx0 < clipW) ? (clipW - lx0) : 0u);
  const uint32_t ph  = std::min<uint32_t>(localPuArea.height, (ly0 < clipH) ? (clipH - ly0) : 0u);

  for (uint32_t dy = 0u; dy < ph; ++dy)
  {
    const size_t rowOff = static_cast<size_t>(ly0 + dy) * MAX_CU_SIZE + lx0;
    for (uint32_t dx = 0u; dx < pw; ++dx)
    {
      const int32_t  e0  = static_cast<int32_t>(edgeX[rowOff + dx]);
      const int32_t  e1  = static_cast<int32_t>(edgeY[rowOff + dx]);
      const uint32_t ax  = static_cast<uint32_t>((e0 < 0) ? -e0 : e0);
      const uint32_t ay  = static_cast<uint32_t>((e1 < 0) ? -e1 : e1);
      const uint32_t mag = ax + ay;
      if (mag == 0u)
      {
        continue;
      }
      totalMag += mag;
      const bool sameSign = ((e0 >= 0 && e1 >= 0) || (e0 < 0 && e1 < 0));
      UInt       angMode  = 26u;
      if (ax >= ay)
      {
        const uint32_t angIdx = findAngleIdx(ay, ax);
        angMode               = sameSign ? (26u + angIdx) : (26u - angIdx);
      }
      else
      {
        const uint32_t angIdx = findAngleIdx(ax, ay);
        angMode               = sameSign ? (10u - angIdx) : (10u + angIdx);
      }
      rawHist[modeToRingBin(angMode)] += mag;
    }
  }

  bool used[35]{};
  Int  count = 0;
  if (totalMag == 0u)
  {
    for (Int i = 0; i < 10 && count < maxAngular; ++i)
    {
      appendUniqueMode(kGradFallback[i], used, outAng, count, maxAngular);
    }
    return count;
  }

  std::array<uint32_t, 32> hist{};
  for (uint32_t b = 0u; b < 32u; ++b)
  {
    hist[b] = rawHist[(b + 31u) & 31u] + (rawHist[b] << 1) + rawHist[(b + 1u) & 31u];
  }

  // Select peaks deterministically (strict > keeps lowest bin index on ties).
  auto findBestBin = [&](const bool skip[32]) -> int
  {
    int      bestIdx = -1;
    uint32_t bestVal = 0u;
    for (uint32_t b = 0u; b < 32u; ++b)
    {
      if (!skip[b] && hist[b] > bestVal)
      {
        bestVal = hist[b];
        bestIdx = static_cast<int>(b);
      }
    }
    return bestIdx;
  };

  bool      masked[32]{};
  const int p1 = findBestBin(masked);
  if (p1 >= 0)
  {
    const uint32_t b1 = static_cast<uint32_t>(p1);
    appendBinModes(b1, used, outAng, count, maxAngular);
    appendBinModes((b1 + 31u) & 31u, used, outAng, count, maxAngular);
    appendBinModes((b1 + 1u) & 31u, used, outAng, count, maxAngular);
    masked[b1]               = true;
    masked[(b1 + 31u) & 31u] = true;
    masked[(b1 + 1u) & 31u]  = true;
  }

  if (count < maxAngular)
  {
    const int p2 = findBestBin(masked);
    if (p2 >= 0)
    {
      const uint32_t b2 = static_cast<uint32_t>(p2);
      appendBinModes(b2, used, outAng, count, maxAngular);
      masked[b2]               = true;
      masked[(b2 + 31u) & 31u] = true;
      masked[(b2 + 1u) & 31u]  = true;
    }
  }

  // Fill any remaining fixed angular quota with highest remaining bins, then fallback defaults.
  while (count < maxAngular)
  {
    bool usedBin[32]{};
    for (UInt i = 0u; i < 32u; ++i)
    {
      usedBin[i] = (i == 0u) ? (used[2u] && used[34u]) : used[i + 2u];
    }
    const int pn = findBestBin(usedBin);
    if (pn < 0)
    {
      break;
    }
    appendBinModes(static_cast<uint32_t>(pn), used, outAng, count, maxAngular);
  }
  for (Int i = 0; i < 10 && count < maxAngular; ++i)
  {
    appendUniqueMode(kGradFallback[i], used, outAng, count, maxAngular);
  }
  return count;
}

Int FlatEncCu::buildGradientRmdCandidateList(
  const std::array<uint8_t, kPreAnalysisAngModes>& angles,
  const Int mpm[NUM_MOST_PROBABLE_MODES], UInt outModes[kMaxGradientRmdCandidates])
{
  bool used[35]{};
  Int  count     = 0;
  auto tryAppend = [&](UInt uiMode)
  {
    appendUniqueMode(uiMode, used, outModes, count, static_cast<Int>(kMaxGradientRmdCandidates));
  };

  tryAppend(PLANAR_IDX);
  tryAppend(DC_IDX);
  for (uint8_t mode : angles)
  {
    tryAppend(mode);
  }
  for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
  {
    if (mpm[i] >= 0 && mpm[i] < 35)
    {
      tryAppend(static_cast<UInt>(mpm[i]));
    }
  }
  return count;
}

void FlatEncCu::runCtuPreAnalysis(const CtuPreAnalysisCfg& cfg, const Pel* origY, ptrdiff_t origStride)
{
  m_ctuClipW = cfg.clipW;
  m_ctuClipH = cfg.clipH;
  m_preTable.puFlags.fill(0u);
  m_preTable.skipCuSplitByEdge.fill(0u);

  if (cfg.clipW == 0u || cfg.clipH == 0u)
  {
    return;
  }

  for (uint32_t y = 0u; y < cfg.clipH; ++y)
  {
    const Pel* srcRow = origY + static_cast<ptrdiff_t>(y) * origStride;
    Pel*       dstRow = m_ctuOrigY.data() + static_cast<size_t>(y) * MAX_CU_SIZE;
    std::memcpy(dstRow, srcRow, static_cast<size_t>(cfg.clipW) * sizeof(Pel));
  }
  computeCtuEdgeMaps(cfg.clipW, cfg.clipH);

  auto preAnalyzePu = [&](uint32_t lx, uint32_t ly, uint32_t puW, uint32_t puH)
  {
    const uint32_t slot = CtuPreAnalysisTable::puSlotIndex(lx, ly, puW);
    const Area     localPu(static_cast<Int>(lx), static_cast<Int>(ly), puW, puH);
    UInt           angList[35]{};
    const Int      angCnt  = selectGradientAngularModes(
      m_ctuLocalEdge[0].data(), m_ctuLocalEdge[1].data(), cfg.clipW, cfg.clipH, localPu,
      static_cast<Int>(kPreAnalysisAngModes), angList);
    assert(angCnt == static_cast<Int>(kPreAnalysisAngModes));
    (void)angCnt;

    UInt baseModes[kPreAnalysisBaseModes]{};
    baseModes[0] = PLANAR_IDX;
    baseModes[1] = DC_IDX;
    for (uint32_t i = 0u; i < kPreAnalysisAngModes; ++i)
    {
      m_preTable.angModes[slot][i] = static_cast<uint8_t>(angList[i]);
      baseModes[2u + i]            = angList[i];
    }

    EDABK_BENCH_INC_RMD();
    initOrigIntraPattern(lx, ly, puW, puH, cfg.clipW, cfg.clipH, cfg.bitDepth,
                         cfg.useStrongIntraSmoothing);

    const UInt    roiWidth  = (puW << 1u) + 1u;
    const UInt    roiHeight = (puH << 1u) + 1u;
    const CPelBuf unfilteredBuf(m_unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(m_filteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf origPu(m_ctuOrigY.data() + static_cast<size_t>(ly) * MAX_CU_SIZE + lx,
                         static_cast<ptrdiff_t>(MAX_CU_SIZE), puW, puH);
    PelBuf        predBuf(m_scratchPred.data(), static_cast<ptrdiff_t>(puW), puW, puH);

    for (uint32_t i = 0u; i < kPreAnalysisBaseModes; ++i)
    {
      const UInt uiMode     = baseModes[i];
      const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puW, puH,
                                                          cfg.chromaFormat, cfg.intraSmoothingDisabled);
      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, cfg.bitDepth, true);
      EDABK_BENCH_ADD_STAGE1_SATD_SAMPLES(puW, puH);
      const Distortion had = RdCost::calcHad(cfg.bitDepth, origPu, predBuf);
      assert(cfg.bitDepth > 8 || had <= 2088960u);
      m_preTable.satd[slot][i] = static_cast<uint32_t>(had);
    }
    m_preTable.puFlags[slot] = CtuPreAnalysisTable::kFlagValid;
    EDABK_BENCH_ADD_RMD_CANDIDATES(kPreAnalysisBaseModes);
  };

  struct PreCuNode
  {
    uint32_t lx;
    uint32_t ly;
    uint32_t w;
    uint32_t h;
    uint32_t depth;
  };
  std::array<PreCuNode, kMaxCuDepth * 3u + 1u> stack{};
  int                                          sp = 0;
  stack[0]                                        = { 0u, 0u, cfg.ctuWidth, cfg.ctuHeight, 0u };

  while (sp >= 0)
  {
    const PreCuNode node       = stack[static_cast<size_t>(sp--)];
    const bool      isBoundary = (node.lx + node.w > cfg.clipW) || (node.ly + node.h > cfg.clipH);
    bool            skipEdge   = false;
    if (!isBoundary)
    {
      skipEdge = shouldSkipCuSplitByEdgeLocal(node.lx, node.ly, node.w, node.depth, cfg.qp);
      if (node.w >= 8u)
      {
        m_preTable.skipCuSplitByEdge[CtuPreAnalysisTable::puSlotIndex(node.lx, node.ly, node.w)] = skipEdge ? 1u : 0u;
      }
      preAnalyzePu(node.lx, node.ly, node.w, node.h);
      if (node.depth == cfg.maxDiff && node.w > (1u << cfg.quadtreeTULog2MinSize) && !skipEdge)
      {
        const uint32_t hw = node.w >> 1u;
        const uint32_t hh = node.h >> 1u;
        for (uint32_t j = 0u; j < 4u; ++j)
        {
          preAnalyzePu(node.lx + (j & 1u) * hw, node.ly + (j >> 1u) * hh, hw, hh);
        }
      }
    }

    if (node.depth < cfg.maxDiff && (isBoundary || !skipEdge))
    {
      const uint32_t hw = node.w >> 1u;
      const uint32_t hh = node.h >> 1u;
      for (int32_t partIdx = 3; partIdx >= 0; --partIdx)
      {
        const uint32_t sx = node.lx + (static_cast<uint32_t>(partIdx) & 1u) * hw;
        const uint32_t sy = node.ly + (static_cast<uint32_t>(partIdx) >> 1u) * hh;
        if (sx < cfg.clipW && sy < cfg.clipH)
        {
          stack[static_cast<size_t>(++sp)] = { sx, sy, hw, hh, node.depth + 1u };
        }
      }
    }
  }
}

Int FlatEncCu::selectLumaRoughModesTopK(const Picture& pic,
                                         const Slice&   slice,
                                         const Area&    puArea,
                                         CPelBuf        origPu,
                                         UInt           outModes[FAST_UDI_MAX_RDMODE_NUM],
                                         Int            outMpm[NUM_MOST_PROBABLE_MODES])
{
  const Int k = getRmdCandidateCount(puArea.width);

  uint64_t candCostList[FAST_UDI_MAX_RDMODE_NUM];
  for (Int i = 0; i < k; ++i)
  {
    outModes[i]     = 0;
    candCostList[i] = FixedPointRdCost::kMaxCost;
  }

  std::array<int32_t, 3> mpm{};
  deriveIntraLumaMPM(pic.pcs, puArea.pos(), m_trialCu.sliceStartCtuTsAddr, m_trialCu.tileIdx,
                     &m_trialCu, mpm);
  for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
  {
    outMpm[i] = mpm[i];
  }

  const Int bitDepth = slice.sps.bitDepths.recon[CHANNEL_TYPE_LUMA];
  PelBuf    predBuf(m_scratchPred.data(), puArea.width, puArea.size());

  if (m_fastRmdMode == FastRmdMode::Full35)
  {
    EDABK_BENCH_INC_RMD();
    initIntraPattern(pic, slice, COMPONENT_Y, puArea, m_trialCu.ctuRsAddr, true, m_trialCu);
    const UInt    roiWidth  = (puArea.width << 1) + 1;
    const UInt    roiHeight = (puArea.height << 1) + 1;
    const CPelBuf unfilteredBuf(m_unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(m_filteredRef.data(), roiWidth, roiWidth, roiHeight);
    for (Int modeIdx = 0; modeIdx < 35; ++modeIdx)
    {
      const UInt uiMode     = UInt(modeIdx);
      const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puArea.width, puArea.height,
                                                          pic.chromaFormat, slice.sps.intraSmoothingDisabled);
      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, bitDepth, true);
      EDABK_BENCH_ADD_SATD_SAMPLES(puArea.width, puArea.height);
      const Distortion uiSad        = RdCost::calcHad(bitDepth, origPu, predBuf);
      const uint32_t   modeFracBits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, uiMode, outMpm);
      const uint64_t   cost         = FixedPointRdCost::calcRmdCostFracBitsQ12(uiSad, modeFracBits, slice.sliceQp);
      updateCandList(uiMode, cost, UInt(k), outModes, candCostList);
    }
    EDABK_BENCH_ADD_RMD_CANDIDATES(35u);
    return k;
  }

  // Stage 2 is the first point at which the real MPM list affects the ranking.
  const uint32_t lx   = static_cast<uint32_t>(puArea.x - m_streamCtuOrig.x);
  const uint32_t ly   = static_cast<uint32_t>(puArea.y - m_streamCtuOrig.y);
  const uint32_t slot = CtuPreAnalysisTable::puSlotIndex(lx, ly, puArea.width);
  assert(m_preTable.isValid(slot));
  UInt modes[kMaxGradientRmdCandidates]{};
  const Int count = buildGradientRmdCandidateList(m_preTable.angModes[slot], outMpm, modes);
  constexpr Int baseCount = static_cast<Int>(kPreAnalysisBaseModes);
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  m_preTable.puFlags[slot] |= CtuPreAnalysisTable::kFlagConsumed;
  const auto end = modes + baseCount;
  EDABK_BENCH_RECORD_STAGE2_MPM0(std::find(modes, end, static_cast<UInt>(outMpm[0])) != end);
#endif
  auto rankMode = [&](UInt mode, Distortion had)
  {
    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);
    const uint64_t cost = FixedPointRdCost::calcRmdCostFracBitsQ12(had, bits, slice.sliceQp);
    updateCandList(mode, cost, UInt(k), outModes, candCostList);
  };
  for (Int i = 0; i < baseCount; ++i)
  {
    rankMode(modes[i], m_preTable.satd[slot][i]);
  }

  // Only missing MPMs require another prediction, using the same original reference.
  if (count > baseCount)
  {
    initOrigIntraPattern(lx, ly, puArea.width, puArea.height, m_ctuClipW, m_ctuClipH, bitDepth,
                         slice.sps.useStrongIntraSmoothing);
    const UInt    roiWidth  = (puArea.width << 1u) + 1u;
    const UInt    roiHeight = (puArea.height << 1u) + 1u;
    const CPelBuf unfilteredBuf(m_unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(m_filteredRef.data(), roiWidth, roiWidth, roiHeight);
    for (Int i = baseCount; i < count; ++i)
    {
      const UInt uiMode     = modes[i];
      const Bool bUseFilter = shouldFilterIntraReferences(COMPONENT_Y, uiMode, puArea.width, puArea.height,
                                                          pic.chromaFormat, slice.sps.intraSmoothingDisabled);
      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf, uiMode, CHANNEL_TYPE_LUMA, bitDepth, true);
      EDABK_BENCH_ADD_LATE_SATD_SAMPLES(puArea.width, puArea.height);
      rankMode(uiMode, RdCost::calcHad(bitDepth, origPu, predBuf));
    }
    EDABK_BENCH_ADD_RMD_CANDIDATES(static_cast<uint32_t>(count - baseCount));
#ifdef EDABK_ENABLE_BENCH_COUNTERS
    const uint64_t totalPuCands = static_cast<uint64_t>(count);
    if (totalPuCands > BenchCounters::instance().maxRmdCandidatesPerPu)
    {
      BenchCounters::instance().maxRmdCandidatesPerPu = totalPuCands;
    }
#endif
  }

  return k;
}

void FlatEncCu::intraCodingTuBlock(Picture&     pic,
                                    const Slice& slice,
                                    ComponentID  compID,
                                    const Area&  tuLumaArea,
                                    UInt         trDepthForCbfCtx,
                                    bool         useTransformSkip,
                                    CPelBuf      origBlk,
                                    PelBuf       recoBlk,
                                    TCoeff*      coeffOut,
                                    bool&        cbfOut,
                                    Distortion&  distOut,
                                    Int          default0Save1Load2)
{
  const Bool        bIsLuma    = isLuma(compID);
  const ChannelType chType     = toChannelType(compID);
  const Int         bitDepth   = slice.sps.bitDepths.recon[chType];
  const Size        tuSize(origBlk.width, origBlk.height);
  const UInt        log2TrSize = static_cast<UInt>(g_aucConvertToBit[tuSize.width]) + 2u;
  const UInt        chMode     = bIsLuma ? m_trialCu.puAtLuma(tuLumaArea.pos()).lumaIntraMode
                                         : m_trialCu.resolvedChromaDir();

  PelBuf predBuf(m_scratchPred.data(), tuSize.width, tuSize);
  PelBuf resiBuf(m_scratchResi.data(), tuSize.width, tuSize);

  if (default0Save1Load2 != 2)
  {
    const Bool bUseFiltered = shouldFilterIntraReferences(
      compID, chMode, tuSize.width, tuSize.height, pic.chromaFormat, slice.sps.intraSmoothingDisabled);
    initIntraPattern(pic, slice, compID, tuLumaArea, m_trialCu.ctuRsAddr, bUseFiltered, m_trialCu);

    const UInt    roiWidth  = (tuSize.width << 1) + 1;
    const UInt    roiHeight = (tuSize.height << 1) + 1;
    const CPelBuf refBuf((bUseFiltered ? m_filteredRef : m_unfilteredRef).data(), roiWidth, roiWidth, roiHeight);
    predictIntra(refBuf, predBuf, chMode, chType, bitDepth, true);

    if (default0Save1Load2 == 1)
    {
      for (UInt y = 0; y < tuSize.height; ++y)
      {
        std::memcpy(m_sharedPredTs[compID].data() + y * tuSize.width, predBuf.row(y), tuSize.width * sizeof(Pel));
      }
    }
  }
  else
  {
    for (UInt y = 0; y < tuSize.height; ++y)
    {
      std::memcpy(predBuf.row(y), m_sharedPredTs[compID].data() + y * tuSize.width, tuSize.width * sizeof(Pel));
    }
  }

  computeResidual(origBlk, predBuf, resiBuf, bitDepth);

  const QpParam cQP(m_trialCu.qp,
                    chType,
                    slice.sps.qpBDOffset[chType],
                    isChroma(compID) ? slice.pps.chromaQpOffset[compID] : 0,
                    pic.chromaFormat);

  TuQuantParams quantParams;
  quantParams.compID                   = compID;
  quantParams.log2TrSize               = log2TrSize;
  quantParams.scalingListType          = getScalingListType(MODE_INTRA, compID);
  quantParams.channelBitDepth          = bitDepth;
  quantParams.maxLog2TrDynamicRange    = slice.sps.maxLog2TrDynamicRange[chType];
  quantParams.isIntraSlice             = slice.isIntra();
  quantParams.isIntraCu                = true;
  quantParams.useTransformSkip         = useTransformSkip;
  quantParams.useDst                   = bIsLuma;
  quantParams.isTransquantBypass       = false;
  quantParams.rotateResidual           = slice.sps.transformSkipRotation && (tuSize.width == 4 && tuSize.height == 4);
  quantParams.extendedPrecision        = slice.sps.extendedPrecision;
  quantParams.signDataHiding           = slice.pps.signDataHidingEnabled;
  quantParams.persistentRiceAdaptation = slice.sps.persistentRiceAdaptation;
  quantParams.golombRiceStatsIdx       = (isChroma(compID) ? 2u : 0u) + (useTransformSkip ? 1u : 0u);
  quantParams.useRootCbfCtx            = false;
  quantParams.qtCbfCtx                 = isChroma(compID) ? trDepthForCbfCtx : (trDepthForCbfCtx == 0u ? 1u : 0u);
  getTUEntropyCodingParameters(quantParams.codingParameters, tuSize.width, tuSize.height, compID,
                               deriveIntraScanType(tuSize.width, compID, Int(chMode)),
                               slice.sps.transformSkipContext && useTransformSkip);

  TCoeff         uiAbsSum = 0;
  const CoeffBuf coefficients(coeffOut, tuSize.width, tuSize);
  assert(!m_trQuant.useRDOQ() && !m_trQuant.useRDOQTS());
  m_trQuant.forwardBlockFixedPoint(quantParams, m_rateTable, resiBuf, coefficients, uiAbsSum, cQP);
  assertQuantizedLevelRange(coeffOut, tuSize.area());
  cbfOut = (uiAbsSum > 0);

  if (uiAbsSum > 0)
  {
    m_trQuant.inverseBlock(quantParams, resiBuf, coefficients, cQP);
  }
  else
  {
    zeroTuBlock(coefficients, resiBuf);
  }

  PelBuf recPicBuf = targetRecSubBuf(pic, compID, lumaToComponent420(tuLumaArea, compID));
  reconstructTuBlock(predBuf, resiBuf, recoBlk, recPicBuf, bitDepth);

  distOut += FixedPointRdCost::calcWeightedSse(bitDepth, recoBlk, origBlk, compID, m_trialCu.qp);
}

void FlatEncCu::buildDeterministicRqtDepth1(const Area& cuArea, PartSize partSize, UInt tuLog2Max)
{
  auto& nodes = m_trialCu.rqt.nodes;
  nodes.clear();

  RQTNode root;
  root.lumaArea  = cuArea;
  root.parentIdx = -1;
  root.trDepth   = 0;
  nodes.push_back(root);

  for (size_t idx = 0; idx < nodes.size(); ++idx)
  {
    const Area    nodeArea   = nodes[idx].lumaArea;
    const uint8_t trDepth    = nodes[idx].trDepth;
    const UInt    log2TrSize = static_cast<UInt>(g_aucConvertToBit[nodeArea.width]) + 2u;
    const bool    forcedSplit = (partSize == SIZE_NxN && trDepth == 0u) || (log2TrSize > tuLog2Max);

    nodes[idx].isSplit       = forcedSplit;
    nodes[idx].splitSignaled = false;

    if (forcedSplit)
    {
      const uint32_t hw = nodeArea.width >> 1;
      const uint32_t hh = nodeArea.height >> 1;
      for (uint32_t q = 0; q < 4u; ++q)
      {
        const int16_t childIdx = static_cast<int16_t>(nodes.size());
        nodes[idx].childIdx[q] = childIdx;

        RQTNode child;
        child.lumaArea  = Area(nodeArea.x + static_cast<Int>((q & 1u) * hw),
                               nodeArea.y + static_cast<Int>((q >> 1u) * hh),
                               hw,
                               hh);
        child.parentIdx = static_cast<int16_t>(idx);
        child.trDepth   = static_cast<uint8_t>(trDepth + 1u);
        nodes.push_back(child);
      }
    }
    else
    {
      const uint32_t      relX = static_cast<uint32_t>(nodeArea.x - cuArea.x);
      const uint32_t      relY = static_cast<uint32_t>(nodeArea.y - cuArea.y);
      TransformBlockSlot& slot = nodes[idx].tb[COMPONENT_Y];
      slot.present             = true;
      slot.cbf                 = false;
      slot.transformSkip       = false;
      slot.tbSize              = nodeArea.size();
      slot.coeffOffset         = zOrderInCtu4x4(relX, relY) * 16u;
    }
  }

  for (RQTNode& node : nodes)
  {
    if ((!node.isSplit && node.lumaArea.width >= 8u) || (node.isSplit && node.lumaArea.width == 8u))
    {
      const uint32_t relX    = static_cast<uint32_t>(node.lumaArea.x - cuArea.x);
      const uint32_t relY    = static_cast<uint32_t>(node.lumaArea.y - cuArea.y);
      const uint32_t offsetC = zOrderInCtu4x4(relX, relY) * 4u;
      const Size     tbSize  = lumaToChroma420(node.lumaArea.size());
      for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
      {
        TransformBlockSlot& slot = node.tb[comp];
        slot.present             = true;
        slot.cbf                 = false;
        slot.transformSkip       = false;
        slot.tbSize              = tbSize;
        slot.coeffOffset         = offsetC;
      }
    }
  }
}

void FlatEncCu::estIntraPredLuma(Picture&     pic,
                                  const Slice& slice,
                                  uint32_t     cuDepth,
                                  Distortion&  outDistY)
{
  const UInt numPUs     = m_trialCu.numPUs;
  Distortion totalDistY = 0;

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  std::array<PuLeafFlags, kMaxRqtNodesPerCtu> bestLeafFlags{};

  for (UInt puIdx = 0; puIdx < numPUs; ++puIdx)
  {
    const Area& puArea = m_trialCu.pus[puIdx].lumaArea;
    const Area  relPuArea(puArea.x - m_trialCu.lumaArea.x,
                          puArea.y - m_trialCu.lumaArea.y,
                          puArea.width,
                          puArea.height);
    const Size    puSize        = puArea.size();
    const UInt    puCoeffOffset = zOrderInCtu4x4(static_cast<UInt>(relPuArea.x), static_cast<UInt>(relPuArea.y)) * 16u;
    const Area    ctuOrigPuArea(puArea.x - m_streamCtuOrig.x,
                                puArea.y - m_streamCtuOrig.y,
                                puArea.width,
                                puArea.height);
    const CPelBuf origPu        = m_ctuOrig.subPlaneBuf(COMPONENT_Y, ctuOrigPuArea);

    Int  lumaPred[NUM_MOST_PROBABLE_MODES] = { -1, -1, -1 };
    UInt rdModeList[FAST_UDI_MAX_RDMODE_NUM]{};
    const Int numModes = selectLumaRoughModesTopK(pic, slice, puArea, origPu, rdModeList, lumaPred);

    std::array<uint16_t, kMaxRqtNodesPerCtu> puLeaves{};
    uint16_t                                 numPuLeaves = 0;
    if (m_trialCu.partSize == SIZE_NxN)
    {
      for (size_t i = 1; i < m_trialCu.rqt.nodes.size(); ++i)
      {
        const RQTNode& n = m_trialCu.rqt.nodes[i];
        if (n.tb[COMPONENT_Y].present && puArea.contains(n.lumaArea.pos()))
        {
          puLeaves[numPuLeaves++] = static_cast<uint16_t>(i);
        }
      }
      assert(numPuLeaves > 0u);
    }
    else
    {
      for (size_t i = 0; i < m_trialCu.rqt.nodes.size(); ++i)
      {
        if (m_trialCu.rqt.nodes[i].tb[COMPONENT_Y].present)
        {
          puLeaves[numPuLeaves++] = static_cast<uint16_t>(i);
        }
      }
    }

    UInt       bestPuMode  = 0;
    Distortion bestPuDistY = 0;
    uint64_t   bestPuCost  = FixedPointRdCost::kMaxCost;

    for (Int modeIdx = 0; modeIdx < numModes; ++modeIdx)
    {
      const UInt candMode = rdModeList[modeIdx];
      m_trialCu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(candMode);

      Distortion modeDistY = 0;
      for (uint16_t li = 0; li < numPuLeaves; ++li)
      {
        RQTNode&     node       = m_trialCu.rqt.nodes[puLeaves[li]];
        const Area&  nodeArea   = node.lumaArea;
        const Size   tuSize     = nodeArea.size();
        const Area   relTuArea(nodeArea.x - m_trialCu.lumaArea.x,
                               nodeArea.y - m_trialCu.lumaArea.y,
                               nodeArea.width,
                               nodeArea.height);
        const Area    ctuOrigTuArea(nodeArea.x - m_streamCtuOrig.x,
                                    nodeArea.y - m_streamCtuOrig.y,
                                    nodeArea.width,
                                    nodeArea.height);
        const CPelBuf origBlk   = m_ctuOrig.subPlaneBuf(COMPONENT_Y, ctuOrigTuArea);
        PelBuf        tempReco(m_scratchReco.data(), tuSize.width, tuSize);
        TCoeff* const coeffPtr  = m_trialCoeffs.y.data() + node.tb[COMPONENT_Y].coeffOffset;

        Bool checkTs = slice.pps.useTransformSkip &&
                       (nodeArea.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
        if (m_trQuant.useTransformSkipFast())
        {
          checkTs &= (m_trialCu.partSize == SIZE_NxN);
        }

        if (checkTs && numPuLeaves == 1u)
        {
          uint64_t   bestTsCost   = FixedPointRdCost::kMaxCost;
          Distortion bestTsDist   = 0;
          bool       bestTsCbf    = false;
          bool       bestTsFlag   = false;
          Int        bestTsModeId = 0;

          for (Int tsMode = 0; tsMode < 2; ++tsMode)
          {
            Distortion distTmp = 0;
            bool       cbfTmp  = false;
            intraCodingTuBlock(pic, slice, COMPONENT_Y, nodeArea, node.trDepth, (tsMode != 0),
                               origBlk, tempReco, coeffPtr, cbfTmp, distTmp, (tsMode == 0) ? 1 : 2);
            node.tb[COMPONENT_Y].cbf           = cbfTmp;
            node.tb[COMPONENT_Y].transformSkip = (tsMode != 0);

            uint64_t costTmp = FixedPointRdCost::kMaxCost;
            if (!(tsMode == 1 && !cbfTmp))
            {
              uint32_t fracBitsTmp = 0u;
              if (m_trialCu.partSize == SIZE_NxN)
              {
                copyCuMetadataWithoutRqt(m_trialCu, m_puEstCu);
                m_puEstCu.rqt.nodes.clear();
                m_puEstCu.rqt.nodes.push_back(node);
                fracBitsTmp = StaticRateEstimator::estimateIntraSubtreeFracBits(
                  m_rateTable, m_puEstCu, slice, true, false, (puIdx == 0u), Int(puIdx), lumaPred, compCoeffs);
              }
              else
              {
                fracBitsTmp = StaticRateEstimator::estimateIntraSubtreeFracBits(
                  m_rateTable, m_trialCu, slice, true, false, true, 0, lumaPred, compCoeffs);
              }
              costTmp = FixedPointRdCost::calcRdCostFracBitsQ16(fracBitsTmp, distTmp, m_trialCu.qp);
            }

            if (costTmp < bestTsCost)
            {
              bestTsCost   = costTmp;
              bestTsDist   = distTmp;
              bestTsCbf    = cbfTmp;
              bestTsFlag   = (tsMode != 0);
              bestTsModeId = tsMode;
              if (tsMode == 0)
              {
                const size_t tuPels = tuSize.area();
                std::memcpy(m_bestTuCoeff.data(), coeffPtr, tuPels * sizeof(TCoeff));
                PelBuf(m_bestTuReco.data(), static_cast<ptrdiff_t>(tuSize.width), tuSize).copyFrom(tempReco);
              }
            }
          }

          node.tb[COMPONENT_Y].cbf           = bestTsCbf;
          node.tb[COMPONENT_Y].transformSkip = bestTsFlag;
          if (bestTsModeId == 0)
          {
            const size_t tuPels = tuSize.area();
            std::memcpy(coeffPtr, m_bestTuCoeff.data(), tuPels * sizeof(TCoeff));
            const CPelBuf savedView(m_bestTuReco.data(), static_cast<ptrdiff_t>(tuSize.width), tuSize);
            targetRecSubBuf(pic, COMPONENT_Y, nodeArea).copyFrom(savedView);
          }
          modeDistY += bestTsDist;
        }
        else
        {
          Distortion distTmp = 0;
          bool       cbfTmp  = false;
          intraCodingTuBlock(pic, slice, COMPONENT_Y, nodeArea, node.trDepth, false,
                             origBlk, tempReco, coeffPtr, cbfTmp, distTmp, 0);
          node.tb[COMPONENT_Y].cbf           = cbfTmp;
          node.tb[COMPONENT_Y].transformSkip = false;
          modeDistY += distTmp;
        }
      }

      uint32_t modeFracBits = 0u;
      if (m_trialCu.partSize == SIZE_NxN)
      {
        copyCuMetadataWithoutRqt(m_trialCu, m_puEstCu);
        m_puEstCu.rqt.nodes.clear();
        for (uint16_t li = 0; li < numPuLeaves; ++li)
        {
          m_puEstCu.rqt.nodes.push_back(m_trialCu.rqt.nodes[puLeaves[li]]);
        }
        modeFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
          m_rateTable, m_puEstCu, slice, true, false, (puIdx == 0u), Int(puIdx), lumaPred, compCoeffs);
      }
      else
      {
        modeFracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
          m_rateTable, m_trialCu, slice, true, false, true, 0, lumaPred, compCoeffs);
      }

      const uint64_t modeCost = FixedPointRdCost::calcRdCostFracBitsQ16(modeFracBits, modeDistY, m_trialCu.qp);
      if (modeCost < bestPuCost)
      {
        bestPuCost  = modeCost;
        bestPuDistY = modeDistY;
        bestPuMode  = candMode;
        for (uint16_t li = 0; li < numPuLeaves; ++li)
        {
          const uint16_t          nIdx = puLeaves[li];
          const TransformBlockSlot& s  = m_trialCu.rqt.nodes[nIdx].tb[COMPONENT_Y];
          bestLeafFlags[nIdx]          = { s.cbf, s.transformSkip };
        }
        std::memcpy(m_bestPuCoeffY.data(), m_trialCoeffs.y.data() + puCoeffOffset, puSize.area() * sizeof(TCoeff));
        const CPelBuf srcRec = targetRecSubBuf(pic, COMPONENT_Y, puArea);
        PelBuf(m_bestPuRecoY.data(), static_cast<ptrdiff_t>(puSize.width), puSize).copyFrom(srcRec);
      }
    }

    totalDistY += bestPuDistY;
    m_trialCu.pus[puIdx].lumaIntraMode = static_cast<uint8_t>(bestPuMode);
    for (uint16_t li = 0; li < numPuLeaves; ++li)
    {
      const uint16_t      nIdx = puLeaves[li];
      TransformBlockSlot& s    = m_trialCu.rqt.nodes[nIdx].tb[COMPONENT_Y];
      s.cbf                    = bestLeafFlags[nIdx].cbf;
      s.transformSkip          = bestLeafFlags[nIdx].transformSkip;
    }
    std::memcpy(m_trialCoeffs.y.data() + puCoeffOffset, m_bestPuCoeffY.data(), puSize.area() * sizeof(TCoeff));
    const CPelBuf savedPuReco(m_bestPuRecoY.data(), static_cast<ptrdiff_t>(puSize.width), puSize);
    m_tempRec[cuDepth]->subPlaneBuf(COMPONENT_Y, relPuArea).copyFrom(savedPuReco);
    targetRecSubBuf(pic, COMPONENT_Y, puArea).copyFrom(savedPuReco);
  }

  outDistY = totalDistY;
}

void FlatEncCu::estIntraPredChroma(Picture&     pic,
                                    const Slice& slice,
                                    uint32_t     cuDepth,
                                    Distortion&  outDistC)
{
  const UInt   numComps     = getNumberValidComponents(pic.chromaFormat);
  const Size   chromaCuSize = lumaToChroma420(m_trialCu.lumaArea.size());
  const Area   relCuArea(0, 0, m_trialCu.lumaArea.width, m_trialCu.lumaArea.height);
  const size_t chromaCuPels = chromaCuSize.area();

  UInt uiModeList[NUM_CHROMA_MODE]{};
  Int  numChromaModes = NUM_CHROMA_MODE;
  if (m_trialCu.lumaArea.width <= 8u)
  {
    const UInt lumaMode = m_trialCu.pus[0].lumaIntraMode;
    uiModeList[0]       = DM_CHROMA_IDX;
    uiModeList[1]       = (lumaMode == PLANAR_IDX) ? DC_IDX : PLANAR_IDX;
    numChromaModes      = 2;
  }
  else
  {
    getAllowedChromaDirs(m_trialCu.pus[0].lumaIntraMode, uiModeList);
  }

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  std::array<ChromaNodeFlags, kMaxRqtNodesPerCtu> bestChromaFlags{};
  const size_t                                    numNodes = m_trialCu.rqt.nodes.size();

  UInt       bestMode = 0;
  Distortion bestDist = 0;
  uint64_t   bestCost = FixedPointRdCost::kMaxCost;

  for (Int uiMode = 0; uiMode < numChromaModes; ++uiMode)
  {
    Distortion uiDist         = 0;
    m_trialCu.chromaIntraMode = static_cast<uint8_t>(uiModeList[uiMode]);

    for (size_t nodeIdx = 0; nodeIdx < numNodes; ++nodeIdx)
    {
      RQTNode& node = m_trialCu.rqt.nodes[nodeIdx];
      if (!node.tb[COMPONENT_Cb].present)
      {
        continue;
      }

      const UInt trDepthCbfCtx = node.trDepth + (node.isSplit ? 1u : 0u);
      const Area relLumaArea(node.lumaArea.x - m_trialCu.lumaArea.x,
                             node.lumaArea.y - m_trialCu.lumaArea.y,
                             node.lumaArea.width,
                             node.lumaArea.height);
      const Size   chromaSize = node.tb[COMPONENT_Cb].tbSize;
      const size_t chromaPels = chromaSize.area();

      Bool checkTransformSkip = slice.pps.useTransformSkip &&
                                (chromaSize.width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
      if (m_trQuant.useTransformSkipFast() && checkTransformSkip)
      {
        const UInt lumaWidthForTsFast = node.isSplit ? (node.lumaArea.width >> 1) : node.lumaArea.width;
        checkTransformSkip &= (lumaWidthForTsFast <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
        if (checkTransformSkip)
        {
          Int nbLumaSkip = 0;
          if (node.isSplit)
          {
            for (int16_t childIdx : node.childIdx)
            {
              nbLumaSkip += m_trialCu.rqt.nodes[static_cast<size_t>(childIdx)].tb[COMPONENT_Y].transformSkip ? 1 : 0;
            }
          }
          else
          {
            nbLumaSkip += node.tb[COMPONENT_Y].transformSkip ? 1 : 0;
          }
          checkTransformSkip &= (nbLumaSkip > 0);
        }
      }

      const Int totalModesToTest = checkTransformSkip ? 2 : 1;
      for (UInt ch = COMPONENT_Cb; ch < numComps; ++ch)
      {
        const ComponentID   compID    = ComponentID(ch);
        TransformBlockSlot& slot      = node.tb[compID];
        TCoeff* const       candCoeff = m_trialCoeffs.data(compID) + slot.coeffOffset;
        const Area          ctuOrigLumaArea(node.lumaArea.x - m_streamCtuOrig.x,
                                            node.lumaArea.y - m_streamCtuOrig.y,
                                            node.lumaArea.width,
                                            node.lumaArea.height);
        const CPelBuf       origBlk   = m_ctuOrig.subPlaneBuf(compID, ctuOrigLumaArea);
        PelBuf              recoBlk   = m_tempRec[cuDepth]->subPlaneBuf(compID, relLumaArea);

        uint64_t   singleCostBest        = FixedPointRdCost::kMaxCost;
        Int        bestModeId            = 0;
        Distortion singleDistC           = 0;
        bool       singleCbfC            = false;
        bool       bestTransformSkipMode = false;

        for (Int tsMode = 0; tsMode < totalModesToTest; ++tsMode)
        {
          const Int  currModeId         = tsMode + 1;
          const Bool isOneMode          = (totalModesToTest == 1);
          const Bool isLastMode         = (currModeId == totalModesToTest);
          const Int  default0Save1Load2 = isOneMode ? 0 : ((tsMode == 0) ? 1 : 2);

          Distortion singleDistCTmp = 0;
          bool       leafCbfTmp     = false;
          intraCodingTuBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, (tsMode != 0),
                             origBlk, recoBlk, candCoeff, leafCbfTmp, singleDistCTmp, default0Save1Load2);

          slot.cbf           = leafCbfTmp;
          slot.transformSkip = (tsMode != 0);

          uint64_t singleCostTmp = 0;
          if ((tsMode == 1) && !leafCbfTmp)
          {
            singleCostTmp = FixedPointRdCost::kMaxCost;
          }
          else if (!isOneMode)
          {
            const uint32_t fracBitsTmp = StaticRateEstimator::estimateIntraChromaBlockFracBits(
              m_rateTable, m_trialCu, compID, slot.cbf, slot.transformSkip,
              CCoeffBuf(candCoeff, static_cast<ptrdiff_t>(chromaSize.width), chromaSize), slice);
            singleCostTmp = FixedPointRdCost::calcRdCostFracBitsQ16(fracBitsTmp, singleDistCTmp, m_trialCu.qp);
          }

          if (singleCostTmp < singleCostBest)
          {
            singleCostBest        = singleCostTmp;
            singleDistC           = singleDistCTmp;
            bestTransformSkipMode = (tsMode != 0);
            bestModeId            = currModeId;
            singleCbfC            = leafCbfTmp;

            if (!isOneMode && !isLastMode)
            {
              std::memcpy(m_bestTuCoeff.data(), candCoeff, chromaPels * sizeof(TCoeff));
              PelBuf(m_bestTuReco.data(), static_cast<ptrdiff_t>(chromaSize.width), chromaSize).copyFrom(recoBlk);
            }
          }
        }

        if (bestModeId < totalModesToTest)
        {
          std::memcpy(candCoeff, m_bestTuCoeff.data(), chromaPels * sizeof(TCoeff));
          const CPelBuf savedView(m_bestTuReco.data(), static_cast<ptrdiff_t>(chromaSize.width), chromaSize);
          recoBlk.copyFrom(savedView);
          targetRecSubBuf(pic, compID, lumaToComponent420(node.lumaArea, compID)).copyFrom(savedView);

          slot.cbf           = singleCbfC;
          slot.transformSkip = bestTransformSkipMode;
        }

        uiDist += singleDistC;
      }
    }

    const Int      dummyPred[NUM_MOST_PROBABLE_MODES] = {};
    const uint32_t fracBits = StaticRateEstimator::estimateIntraSubtreeFracBits(
      m_rateTable, m_trialCu, slice, false, true, true, -1, dummyPred, compCoeffs);
    const uint64_t dCost = FixedPointRdCost::calcRdCostFracBitsQ16(fracBits, uiDist, m_trialCu.qp);

    if (dCost < bestCost)
    {
      bestCost = dCost;
      bestDist = uiDist;
      bestMode = uiModeList[uiMode];
      for (size_t i = 0; i < numNodes; ++i)
      {
        const RQTNode& n = m_trialCu.rqt.nodes[i];
        bestChromaFlags[i] = {
          n.tb[COMPONENT_Cb].present, n.tb[COMPONENT_Cb].cbf, n.tb[COMPONENT_Cb].transformSkip,
          n.tb[COMPONENT_Cr].present, n.tb[COMPONENT_Cr].cbf, n.tb[COMPONENT_Cr].transformSkip,
        };
      }
      for (UInt c = COMPONENT_Cb; c < numComps; ++c)
      {
        const ComponentID compID = ComponentID(c);
        const UInt        idx    = c - COMPONENT_Cb;
        std::memcpy(m_bestChromaCoeff[idx].data(), m_trialCoeffs.data(compID), chromaCuPels * sizeof(TCoeff));
        PelBuf(m_bestChromaReco[idx].data(), static_cast<ptrdiff_t>(chromaCuSize.width), chromaCuSize)
          .copyFrom(m_tempRec[cuDepth]->subPlaneBuf(compID, relCuArea));
      }
    }
  }

  m_trialCu.chromaIntraMode = static_cast<uint8_t>(bestMode);
  for (size_t i = 0; i < numNodes; ++i)
  {
    RQTNode& n = m_trialCu.rqt.nodes[i];
    if (bestChromaFlags[i].cbPresent)
    {
      n.tb[COMPONENT_Cb].cbf           = bestChromaFlags[i].cbCbf;
      n.tb[COMPONENT_Cb].transformSkip = bestChromaFlags[i].cbTs;
    }
    if (bestChromaFlags[i].crPresent)
    {
      n.tb[COMPONENT_Cr].cbf           = bestChromaFlags[i].crCbf;
      n.tb[COMPONENT_Cr].transformSkip = bestChromaFlags[i].crTs;
    }
  }

  for (UInt c = COMPONENT_Cb; c < numComps; ++c)
  {
    const ComponentID compID = ComponentID(c);
    const UInt        idx    = c - COMPONENT_Cb;
    std::memcpy(m_trialCoeffs.data(compID), m_bestChromaCoeff[idx].data(), chromaCuPels * sizeof(TCoeff));
    const CPelBuf savedView(m_bestChromaReco[idx].data(), static_cast<ptrdiff_t>(chromaCuSize.width), chromaCuSize);
    m_tempRec[cuDepth]->subPlaneBuf(compID, relCuArea).copyFrom(savedView);
    targetRecSubBuf(pic, compID, lumaToComponent420(m_trialCu.lumaArea, compID)).copyFrom(savedView);
  }

  outDistC = bestDist;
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

  m_trialCu.cuId                = INVALID_CU_ID;
  m_trialCu.ctuRsAddr           = ctuRsAddr;
  m_trialCu.sliceStartCtuTsAddr = slice.sliceCurStartCtuTsAddr;
  m_trialCu.tileIdx             = pic.tileIdxMap[ctuRsAddr];
  m_trialCu.lumaArea            = cuArea;
  m_trialCu.cuDepth             = static_cast<uint8_t>(depth);
  m_trialCu.partSize            = partSize;
  m_trialCu.qp                  = static_cast<int8_t>(slice.sliceQp);
  m_trialCu.chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);

  if (partSize == SIZE_NxN)
  {
    m_trialCu.numPUs = 4u;
    const UInt hw    = cuArea.width >> 1;
    const UInt hh    = cuArea.height >> 1;
    for (UInt j = 0; j < 4u; ++j)
    {
      m_trialCu.pus[j].lumaArea = Area(cuArea.x + static_cast<Int>((j & 1u) * hw),
                                       cuArea.y + static_cast<Int>((j >> 1u) * hh),
                                       hw,
                                       hh);
      m_trialCu.pus[j].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
    }
  }
  else
  {
    m_trialCu.numPUs               = 1u;
    m_trialCu.pus[0].lumaArea      = cuArea;
    m_trialCu.pus[0].lumaIntraMode = static_cast<uint8_t>(DC_IDX);
  }

  const size_t lumaSamples   = cuArea.size().area();
  const size_t chromaSamples = lumaToChroma420(cuArea.size()).area();
  std::memset(m_trialCoeffs.y.data(), 0, lumaSamples * sizeof(TCoeff));
  std::memset(m_trialCoeffs.cb.data(), 0, chromaSamples * sizeof(TCoeff));
  std::memset(m_trialCoeffs.cr.data(), 0, chromaSamples * sizeof(TCoeff));

  buildDeterministicRqtDepth1(cuArea, partSize, slice.sps.quadtreeTULog2MaxSize);

  Distortion distY = 0;
  estIntraPredLuma(pic, slice, depth, distY);

  {
    const Area localArea(0, 0, cuArea.width, cuArea.height);
    targetRecSubBuf(pic, COMPONENT_Y, cuArea).copyFrom(m_tempRec[depth]->subPlaneBuf(COMPONENT_Y, localArea));
  }

  Distortion distC = 0;
  if (pic.chromaFormat != CHROMA_400)
  {
    estIntraPredChroma(pic, slice, depth, distC);
  }
  const Distortion totalDist = distY + distC;

  Int lumaPreds[4][NUM_MOST_PROBABLE_MODES] = {};
  for (UInt j = 0; j < m_trialCu.numPUs; ++j)
  {
    std::array<int32_t, 3> mpm{};
    deriveIntraLumaMPM(pic.pcs, m_trialCu.pus[j].lumaArea.pos(), m_trialCu.sliceStartCtuTsAddr, m_trialCu.tileIdx,
                       &m_trialCu, mpm);
    for (UInt k = 0; k < NUM_MOST_PROBABLE_MODES; ++k)
    {
      lumaPreds[j][k] = mpm[k];
    }
  }

  const std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs = {
    m_trialCoeffs.y.data(), m_trialCoeffs.cb.data(), m_trialCoeffs.cr.data()
  };

  const uint32_t totalFracBits = StaticRateEstimator::estimateIntraCuFracBits(m_rateTable, m_trialCu, slice, lumaPreds, compCoeffs);
  const uint64_t totalCost     = FixedPointRdCost::calcRdCostFracBitsQ16(totalFracBits, totalDist, m_trialCu.qp);

  if (totalCost < frame.bestCost)
  {
    frame.bestCost     = totalCost;
    frame.bestFracBits = totalFracBits;
    frame.bestDist     = totalDist;
    std::swap(m_bestRec[depth], m_tempRec[depth]);

    std::memcpy(m_bestCoeff[depth]->y.data(), m_trialCoeffs.y.data(), lumaSamples * sizeof(TCoeff));
    std::memcpy(m_bestCoeff[depth]->cb.data(), m_trialCoeffs.cb.data(), chromaSamples * sizeof(TCoeff));
    std::memcpy(m_bestCoeff[depth]->cr.data(), m_trialCoeffs.cr.data(), chromaSamples * sizeof(TCoeff));

    const uint16_t numRqtNodes = static_cast<uint16_t>(m_trialCu.rqt.nodes.size());
    assert(numRqtNodes <= kMaxRqtNodesPerCtu);
    for (uint16_t i = 0; i < numRqtNodes; ++i)
    {
      frame.bestRqtPool[i] = m_trialCu.rqt.nodes[i];
    }
    frame.bestRqtCount = numRqtNodes;

    CuLeaf& leaf             = frame.bestLeaves[0];
    leaf.ctuRsAddr           = m_trialCu.ctuRsAddr;
    leaf.sliceStartCtuTsAddr = m_trialCu.sliceStartCtuTsAddr;
    leaf.tileIdx             = m_trialCu.tileIdx;
    leaf.lumaArea            = m_trialCu.lumaArea;
    leaf.cuDepth             = m_trialCu.cuDepth;
    leaf.partSize            = m_trialCu.partSize;
    leaf.qp                  = m_trialCu.qp;
    leaf.chromaIntraMode     = m_trialCu.chromaIntraMode;
    leaf.numPUs              = m_trialCu.numPUs;
    leaf.pus                 = m_trialCu.pus;
    leaf.rqtStart            = 0;
    leaf.rqtCount            = numRqtNodes;
    frame.bestLeafCount      = 1u;

    bool allZero = true;
    for (uint16_t i = 0; i < numRqtNodes && allZero; ++i)
    {
      const RQTNode& n = m_trialCu.rqt.nodes[i];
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
                                      const CoeffBlock&   ctuCoeffs)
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

  m_streamCtuOrig = ctuOrig;
  pic.pcs.clearRegion(ctuRsAddr, ctuArea);
  if (!clipped.empty())
  {
    loadCtuOrigFromOrgFrame(pic.chromaFormat, orgFrame, clipped);
  }
  loadStreamCanvasRefs(pic, ctuOrig, refs);
  compressCtuCore(pic, ctuRsAddr, slice);
}

void FlatEncCu::compressCtuCore(Picture& pic, UInt ctuRsAddr, const Slice& slice)
{
  EDABK_BENCH_INC_CTU();
  const Position ctuOrig   = pic.pcs.ctuOrigin(ctuRsAddr);
  const uint32_t picWidth  = static_cast<uint32_t>(pic.picWidth);
  const uint32_t picHeight = static_cast<uint32_t>(pic.picHeight);
  const UInt     maxDiff   = slice.sps.log2DiffMaxMinCodingBlockSize;

  {
    CuStackFrame& root   = m_stack[0];
    root.cuArea          = Area(ctuOrig.x, ctuOrig.y, slice.sps.ctuWidth, slice.sps.ctuHeight);
    root.entered         = false;
    root.partIdxInParent = 0;
    if (m_fastRmdMode == FastRmdMode::Gradient10)
    {
      const Area        clipped = root.cuArea.clipTo(picWidth, picHeight);
      const CPelBuf     orgY    = m_ctuOrig.planeBuf(COMPONENT_Y);
      CtuPreAnalysisCfg preCfg{};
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
      runCtuPreAnalysis(preCfg, orgY.buf, orgY.stride);
    }
    else
    {
      precomputeCtuEdgeMaps(pic, root.cuArea);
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
          skipCuSplitByEdge = (m_preTable.skipCuSplitByEdge[CtuPreAnalysisTable::puSlotIndex(lx, ly, f.cuArea.width)] != 0u);
        }
        else
        {
          skipCuSplitByEdge = shouldSkipCuSplitByEdgeLocal(lx, ly, f.cuArea.width, d, slice.sliceQp);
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
          addSplitFlagFracBits(pic, slice, f.cuArea, d, false, f.bestFracBits);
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
        addSplitFlagFracBits(pic, slice, f.cuArea, d, true, f.splitFracBits);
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
          targetRecSubBuf(pic, comp, lumaToComponent420(clipped, comp)).copyFrom(m_bestRec[d]->subPlaneBuf(comp, localArea));
        }
      }
    }

    if (d == 0u)
    {
      publishFinalCtuToPcs(pic, ctuRsAddr, f.cuArea, f, *m_bestCoeff[0]);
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
      assert(rqtBase + f.bestRqtCount <= kMaxRqtNodesPerCtu);
      for (uint16_t i = 0; i < f.bestRqtCount; ++i)
      {
        p.splitRqtPool[rqtBase + i] = f.bestRqtPool[i];
      }
      p.splitRqtCount = static_cast<uint16_t>(rqtBase + f.bestRqtCount);

      assert(p.splitLeafCount + f.bestLeafCount <= kMaxLeavesPerCtu);
      for (uint16_t i = 0; i < f.bestLeafCount; ++i)
      {
        CuLeaf leaf      = f.bestLeaves[i];
        leaf.rqtStart    = static_cast<uint16_t>(leaf.rqtStart + rqtBase);
        p.splitLeaves[p.splitLeafCount++] = leaf;
      }

      const size_t qLumaPels   = f.cuArea.size().area();
      const size_t qChromaPels = lumaToChroma420(f.cuArea.size()).area();
      std::memcpy(m_splitCoeff[d - 1u]->y.data() + partIdx * qLumaPels,
                  m_bestCoeff[d]->y.data(), qLumaPels * sizeof(TCoeff));
      std::memcpy(m_splitCoeff[d - 1u]->cb.data() + partIdx * qChromaPels,
                  m_bestCoeff[d]->cb.data(), qChromaPels * sizeof(TCoeff));
      std::memcpy(m_splitCoeff[d - 1u]->cr.data() + partIdx * qChromaPels,
                  m_bestCoeff[d]->cr.data(), qChromaPels * sizeof(TCoeff));

      const UInt hw = f.cuArea.width;
      const UInt hh = f.cuArea.height;
      const Area dstLumaArea(static_cast<Int>((partIdx & 1u) * hw), static_cast<Int>((partIdx >> 1u) * hh), hw, hh);
      for (UInt c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        const ComponentID comp = ComponentID(c);
        m_tempRec[d - 1u]->subPlaneBuf(comp, dstLumaArea).copyFrom(m_bestRec[d]->planeBuf(comp));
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
    uint32_t prePus     = 0u;
    uint32_t usedPus    = 0u;
    uint64_t wastedSatd = 0u;
    for (uint32_t s = 0u; s < kMaxPreAnalysisPus; ++s)
    {
      const uint8_t fl = m_preTable.puFlags[s];
      if ((fl & CtuPreAnalysisTable::kFlagValid) == 0u)
      {
        continue;
      }
      ++prePus;
      if ((fl & CtuPreAnalysisTable::kFlagConsumed) != 0u)
      {
        ++usedPus;
      }
      else
      {
        const uint64_t puAreaPels = (s == 0u) ? 4096ull : ((s < 5u) ? 1024ull : ((s < 21u) ? 256ull : ((s < 85u) ? 64ull : 16ull)));
        wastedSatd += kPreAnalysisBaseModes * puAreaPels;
      }
    }
    EDABK_BENCH_RECORD_PRE_USAGE(prePus, usedPus, wastedSatd);
  }
#endif
}
