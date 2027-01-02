/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "IntraPreAnalysis.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/IntraPrediction.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

namespace
{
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

void IntraPreAnalysis::prepareEdges(const Pel* origY, ptrdiff_t origStride, uint32_t clipW, uint32_t clipH)
{
  m_ctuClipW = clipW;
  m_ctuClipH = clipH;
#ifdef EDABK_RMD_RECON_REF
  m_preTable.skipCu8NxNMask = 0ull;
#endif
  if (clipW == 0u || clipH == 0u)
  {
    return;
  }
  for (uint32_t y = 0u; y < clipH; ++y)
  {
    const Pel* srcRow = origY + static_cast<ptrdiff_t>(y) * origStride;
    Pel*       dstRow = m_ctuOrigY.data() + static_cast<size_t>(y) * MAX_CU_SIZE;
    std::memcpy(dstRow, srcRow, static_cast<size_t>(clipW) * sizeof(Pel));
  }
  computeCtuEdgeMaps(clipW, clipH);
  computeCtuTsFlags(clipW, clipH);
}

#ifdef EDABK_RMD_RECON_REF
IntraPreAnalysis::Cu8GradAniso IntraPreAnalysis::computeCu8Aniso(uint32_t lx, uint32_t ly) const
{
  uint32_t maxM4 = 0u;
  uint32_t s0    = 0u;
  uint32_t s1    = 0u;
  uint32_t s2    = 0u;
  uint32_t s3    = 0u;
  int32_t  se0   = 0;
  int32_t  se1   = 0;

  for (uint32_t q = 0u; q < 4u; ++q)
  {
    const uint32_t qx = lx + ((q & 1u) << 2u);
    const uint32_t qy = ly + ((q >> 1u) << 2u);
    uint32_t       m4 = 0u;
    for (uint32_t dy = 0u; dy < 4u; ++dy)
    {
      const size_t rowOff = static_cast<size_t>(qy + dy) * MAX_CU_SIZE + qx;
      for (uint32_t dx = 0u; dx < 4u; ++dx)
      {
        const size_t   idx = rowOff + dx;
        const int32_t  e0  = static_cast<int32_t>(m_ctuLocalEdge[0][idx]);
        const int32_t  e1  = static_cast<int32_t>(m_ctuLocalEdge[1][idx]);
        const int32_t  e2  = static_cast<int32_t>(m_ctuLocalEdge[2][idx]);
        const int32_t  e3  = static_cast<int32_t>(m_ctuLocalEdge[3][idx]);
        const uint32_t a0  = static_cast<uint32_t>((e0 < 0) ? -e0 : e0);
        const uint32_t a1  = static_cast<uint32_t>((e1 < 0) ? -e1 : e1);
        const uint32_t a2  = static_cast<uint32_t>((e2 < 0) ? -e2 : e2);
        const uint32_t a3  = static_cast<uint32_t>((e3 < 0) ? -e3 : e3);
        m4 += a0 + a1;
        s0 += a0;
        s1 += a1;
        s2 += a2;
        s3 += a3;
        se0 += e0;
        se1 += e1;
      }
    }
    if (m4 > maxM4)
    {
      maxM4 = m4;
    }
  }

  Cu8GradAniso out{};
  out.maxM4 = maxM4;
  out.m8    = s0 + s1;
  out.d8    = s2 + s3;
  out.ah8   = (s0 >= s1) ? (s0 - s1) : (s1 - s0);
  out.ad8   = (s2 >= s3) ? (s2 - s3) : (s3 - s2);
  out.sg8   = static_cast<uint32_t>((se0 < 0) ? -se0 : se0) + static_cast<uint32_t>((se1 < 0) ? -se1 : se1);
  return out;
}

bool IntraPreAnalysis::hasAllowTs4x4InBlock(uint32_t lx, uint32_t ly, uint32_t blockSize) const
{
  const uint32_t xEnd = std::min<uint32_t>(lx + blockSize, m_ctuClipW);
  const uint32_t yEnd = std::min<uint32_t>(ly + blockSize, m_ctuClipH);
  for (uint32_t y = ly; y < yEnd; y += 4u)
  {
    for (uint32_t x = lx; x < xEnd; x += 4u)
    {
      if (m_preTable.allowTs4x4[CtuPreAnalysisTable::ts4x4SlotIndex(x, y)] != 0u)
      {
        return true;
      }
    }
  }
  return false;
}
#endif

void IntraPreAnalysis::computeCtuTsFlags(uint32_t clipW, uint32_t clipH)
{
  m_preTable.allowTs4x4.fill(0u);
  const uint32_t blocksX = (clipW + 3u) >> 2u;
  const uint32_t blocksY = (clipH + 3u) >> 2u;
  for (uint32_t by = 0u; by < blocksY; ++by)
  {
    const uint32_t y0 = by << 2u;
    const uint32_t bh = std::min<uint32_t>(4u, clipH - y0);
    for (uint32_t bx = 0u; bx < blocksX; ++bx)
    {
      const uint32_t x0      = bx << 2u;
      const uint32_t bw      = std::min<uint32_t>(4u, clipW - x0);
      int32_t        maxJump = 0;
      for (uint32_t r = 0u; r < bh; ++r)
      {
        const Pel* row = m_ctuOrigY.data() + (y0 + r) * MAX_CU_SIZE + x0;
        for (uint32_t c = 1u; c < bw; ++c)
        {
          const int32_t d = std::abs(static_cast<int32_t>(row[c]) - static_cast<int32_t>(row[c - 1u]));
          if (d > maxJump)
          {
            maxJump = d;
          }
        }
        if (r > 0u)
        {
          const Pel* prev = m_ctuOrigY.data() + (y0 + r - 1u) * MAX_CU_SIZE + x0;
          for (uint32_t c = 0u; c < bw; ++c)
          {
            const int32_t d = std::abs(static_cast<int32_t>(row[c]) - static_cast<int32_t>(prev[c]));
            if (d > maxJump)
            {
              maxJump = d;
            }
          }
        }
      }
      m_preTable.allowTs4x4[(by << 4u) | bx] = (maxJump >= kTsMaxJumpThresh) ? 1u : 0u;
    }
  }
}

void IntraPreAnalysis::computeCtuEdgeMaps(uint32_t clipW, uint32_t clipH)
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

void IntraPreAnalysis::computeBlockEdgeMetrics(uint32_t lx,
                                                uint32_t ly,
                                                uint32_t blockSize,
                                                uint32_t log2BlockSize,
                                                int32_t  outG[4],
                                                int32_t  outL[4],
                                                int32_t& outSubGMaxH,
                                                int32_t& outSubGMaxV,
                                                bool     computeSubStrips) const
{
  const uint32_t shift      = 2u * log2BlockSize;
  const uint32_t half       = blockSize >> 1;
  const uint32_t quartShift = (log2BlockSize >= 2u) ? (log2BlockSize - 2u) : 0u;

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
    const uint32_t bandH  = computeSubStrips ? (ry >> quartShift) : 0u;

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
        stripV[rx >> quartShift] += sV * devY;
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
bool IntraPreAnalysis::shouldSkipCuSplitByEdgeLocal(uint32_t lx,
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

void IntraPreAnalysis::initOrigIntraPattern(uint32_t lx, uint32_t ly, uint32_t puWidth, uint32_t puHeight,
                                            Int bitDepth, bool useStrongIntraSmoothing, IntraPredictionScratch& scratch) const
{
  const uint32_t clipW = m_ctuClipW;
  const uint32_t clipH = m_ctuClipH;
  Bool bNeighborFlags[4 * MAX_NUM_PART_IDXS_IN_CTU_WIDTH + 1] = {};
  buildIntraCtuOrigRefAvailabilityFlags(lx, ly, puWidth, puHeight, clipW, clipH, bNeighborFlags);

  const UInt    uiROIWidth  = (puWidth << 1u) + 1u;
  const UInt    uiROIHeight = (puHeight << 1u) + 1u;
  const CPelBuf origCtuBuf(m_ctuOrigY.data(), static_cast<ptrdiff_t>(MAX_CU_SIZE), clipW, clipH);
  PelBuf        reference(scratch.unfilteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);
  PelBuf        filtered(scratch.filteredRef.data(), uiROIWidth, uiROIWidth, uiROIHeight);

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

Int IntraPreAnalysis::selectGradientAngularModes(const int16_t* edgeX,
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

void IntraPreAnalysis::runCtuPreAnalysis(const CtuPreAnalysisCfg& cfg, const Pel* origY, ptrdiff_t origStride,
                                         IntraPredictionScratch& scratch)
{
  prepareEdges(origY, origStride, cfg.clipW, cfg.clipH);
  m_preTable.puFlags.fill(0u);
  m_preTable.skipCuSplitByEdge.fill(0u);
#ifdef EDABK_RMD_RECON_REF
  m_preTable.skipCu8NxNMask = 0ull;
#endif

  if (cfg.clipW == 0u || cfg.clipH == 0u)
  {
    return;
  }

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

#ifdef EDABK_RMD_RECON_REF
    (void)scratch;
    for (uint32_t i = 0u; i < kPreAnalysisAngModes; ++i)
    {
      m_preTable.angModes[slot][i] = static_cast<uint8_t>(angList[i]);
    }
#else
    UInt baseModes[kPreAnalysisBaseModes]{};
    baseModes[0] = PLANAR_IDX;
    baseModes[1] = DC_IDX;
    for (uint32_t i = 0u; i < kPreAnalysisAngModes; ++i)
    {
      m_preTable.angModes[slot][i] = static_cast<uint8_t>(angList[i]);
      baseModes[2u + i]            = angList[i];
    }

    EDABK_BENCH_INC_RMD();
    initOrigIntraPattern(lx, ly, puW, puH, cfg.bitDepth, cfg.useStrongIntraSmoothing, scratch);

    const UInt    roiWidth  = (puW << 1u) + 1u;
    const UInt    roiHeight = (puH << 1u) + 1u;
    const CPelBuf unfilteredBuf(scratch.unfilteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf filteredBuf(scratch.filteredRef.data(), roiWidth, roiWidth, roiHeight);
    const CPelBuf origPu(m_ctuOrigY.data() + static_cast<size_t>(ly) * MAX_CU_SIZE + lx,
                         static_cast<ptrdiff_t>(MAX_CU_SIZE), puW, puH);
    PelBuf        predBuf(scratch.pred.data(), static_cast<ptrdiff_t>(puW), puW, puH);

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
    EDABK_BENCH_ADD_RMD_CANDIDATES(kPreAnalysisBaseModes);
#endif
    m_preTable.puFlags[slot] = CtuPreAnalysisTable::kFlagValid;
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
#ifdef EDABK_RMD_RECON_REF
        bool skipNxN = false;
        if (node.w == 8u && node.h == 8u && node.lx < 64u && node.ly < 64u)
        {
          const Cu8GradAniso a = computeCu8Aniso(node.lx, node.ly);
          skipNxN = (a.maxM4 < 256u) &&
                    (cfg.qp >= 30 || a.maxM4 < 64u ||
                     (((a.ah8 << 2u) < a.m8) && (a.d8 == 0u || (a.ad8 << 2u) < a.d8) &&
                      ((a.sg8 << 2u) < a.m8)));
        }
        if (skipNxN)
        {
          m_preTable.skipCu8NxNMask |= (uint64_t(1) << CtuPreAnalysisTable::cu8SlotIndex(node.lx, node.ly));
        }
        else
#endif
        {
          const uint32_t hw = node.w >> 1u;
          const uint32_t hh = node.h >> 1u;
          for (uint32_t j = 0u; j < 4u; ++j)
          {
            preAnalyzePu(node.lx + (j & 1u) * hw, node.ly + (j >> 1u) * hh, hw, hh);
          }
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

#ifdef EDABK_ENABLE_BENCH_COUNTERS
void IntraPreAnalysis::recordUsage() const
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
#ifndef EDABK_RMD_RECON_REF
    else
    {
      const uint64_t puAreaPels = (s == 0u) ? 4096ull : ((s < 5u) ? 1024ull : ((s < 21u) ? 256ull : ((s < 85u) ? 64ull : 16ull)));
      wastedSatd += kPreAnalysisBaseModes * puAreaPels;
    }
#endif
  }
  EDABK_BENCH_RECORD_PRE_USAGE(prePus, usedPus, wastedSatd);
}
#endif
