#include "DeblockingFilter.h"
#include "ChromaFormat.h"

#include <algorithm>
#include <cstdlib>

namespace
{
constexpr Int kDefaultIntraTcOffset = 2;

const UChar kTcTable[MAX_QP + 1 + kDefaultIntraTcOffset] =
{
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 9, 10, 11, 13, 14, 16, 18, 20, 22, 24
};

const UChar kBetaTable[MAX_QP + 1] =
{
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
  16, 17, 18, 20, 22, 24, 26, 28, 30, 32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62, 64
};

inline Int calcDP(const Pel* src, Int offset)
{
  return std::abs(src[-offset * 3] - 2 * src[-offset * 2] + src[-offset]);
}

inline Int calcDQ(const Pel* src, Int offset)
{
  return std::abs(src[0] - 2 * src[offset] + src[offset * 2]);
}

inline bool useStrongFiltering(Int offset, Int d, Int beta, Int tc, const Pel* src)
{
  const Pel m4 = src[0];
  const Pel m3 = src[-offset];
  const Pel m7 = src[offset * 3];
  const Pel m0 = src[-offset * 4];
  const Int dStrong = std::abs(m0 - m3) + std::abs(m7 - m4);
  return (dStrong < (beta >> 3)) && (d < (beta >> 2)) && (std::abs(m3 - m4) < ((tc * 5 + 1) >> 1));
}

inline void filterLumaPel(Pel* src, Int offset, Int tc, bool strong, bool disableP, bool disableQ,
                          Int thrCut, bool filterSecondP, bool filterSecondQ, Int bitDepth)
{
  const Pel m4 = src[0];
  const Pel m3 = src[-offset];
  const Pel m5 = src[offset];
  const Pel m2 = src[-offset * 2];
  const Pel m6 = src[offset * 2];
  const Pel m1 = src[-offset * 3];
  const Pel m7 = src[offset * 3];
  const Pel m0 = src[-offset * 4];

  if (strong)
  {
    src[-offset]     = Clip3(m3 - 2 * tc, m3 + 2 * tc, ((m1 + 2 * m2 + 2 * m3 + 2 * m4 + m5 + 4) >> 3));
    src[0]           = Clip3(m4 - 2 * tc, m4 + 2 * tc, ((m2 + 2 * m3 + 2 * m4 + 2 * m5 + m6 + 4) >> 3));
    src[-offset * 2] = Clip3(m2 - 2 * tc, m2 + 2 * tc, ((m1 + m2 + m3 + m4 + 2) >> 2));
    src[offset]      = Clip3(m5 - 2 * tc, m5 + 2 * tc, ((m3 + m4 + m5 + m6 + 2) >> 2));
    src[-offset * 3] = Clip3(m1 - 2 * tc, m1 + 2 * tc, ((2 * m0 + 3 * m1 + m2 + m3 + m4 + 4) >> 3));
    src[offset * 2]  = Clip3(m6 - 2 * tc, m6 + 2 * tc, ((m3 + m4 + m5 + 3 * m6 + 2 * m7 + 4) >> 3));
  }
  else
  {
    Int delta = (9 * (m4 - m3) - 3 * (m5 - m2) + 8) >> 4;
    if (std::abs(delta) < thrCut)
    {
      delta = Clip3(-tc, tc, delta);
      src[-offset] = ClipBD((m3 + delta), bitDepth);
      src[0]       = ClipBD((m4 - delta), bitDepth);

      const Int tc2 = tc >> 1;
      if (filterSecondP)
      {
        const Int delta1 = Clip3(-tc2, tc2, ((((m1 + m3 + 1) >> 1) - m2 + delta) >> 1));
        src[-offset * 2] = ClipBD((m2 + delta1), bitDepth);
      }
      if (filterSecondQ)
      {
        const Int delta2 = Clip3(-tc2, tc2, ((((m6 + m4 + 1) >> 1) - m5 - delta) >> 1));
        src[offset] = ClipBD((m5 + delta2), bitDepth);
      }
    }
  }

  if (disableP)
  {
    src[-offset]     = m3;
    src[-offset * 2] = m2;
    src[-offset * 3] = m1;
  }
  if (disableQ)
  {
    src[0]          = m4;
    src[offset]     = m5;
    src[offset * 2] = m6;
  }
}

inline void filterChromaPel(Pel* src, Int offset, Int tc, bool disableP, bool disableQ, Int bitDepth)
{
  const Pel m4 = src[0];
  const Pel m3 = src[-offset];
  const Pel m5 = src[offset];
  const Pel m2 = src[-offset * 2];

  const Int delta = Clip3(-tc, tc, ((((m4 - m3) * 4) + m2 - m5 + 4) >> 3));
  src[-offset] = ClipBD((m3 + delta), bitDepth);
  src[0]       = ClipBD((m4 - delta), bitDepth);

  if (disableP) src[-offset] = m3;
  if (disableQ) src[0]       = m4;
}
} // namespace

Int deblockBeta(Int qp)
{
  return kBetaTable[Clip3(0, MAX_QP, qp)];
}

void filterDeblockSegment(PelBuf rec, ChromaFormat chromaFormat, Int bitDepth, Int chromaQpOffset,
                          Int betaOffsetDiv2, Int tcOffsetDiv2,
                          UInt lumaX, UInt lumaY, DeblockEdgeDir direction,
                          ComponentID component, UInt strength, Int qpP, Int qpQ, UInt length,
                          bool disableP, bool disableQ)
{
  const UInt x = lumaX >> getComponentScaleX(component, chromaFormat);
  const UInt y = lumaY >> getComponentScaleY(component, chromaFormat);
  const Int stride = static_cast<Int>(rec.stride);
  Pel* src = rec.buf + y * stride + x;
  const Int across = direction == EDGE_VER ? 1 : stride;
  const Int along = direction == EDGE_VER ? stride : 1;
  const Int scale = 1 << (bitDepth - 8);

  Int qp = (qpP + qpQ + 1) >> 1;
  if (isChroma(component))
  {
    qp += chromaQpOffset;
    if (qp >= chromaQPMappingTableSize)
      qp = chromaFormat == CHROMA_420 ? qp - 6 : std::min(qp, 51);
    else if (qp >= 0)
      qp = getScaledChromaQP(qp, chromaFormat);
  }

  const Int tcIndex = qp + kDefaultIntraTcOffset * (Int(strength) - 1) + 2 * tcOffsetDiv2;
  const Int tc = kTcTable[Clip3(0, MAX_QP + kDefaultIntraTcOffset, tcIndex)] * scale;

  if (isChroma(component))
  {
    for (UInt i = 0; i < length; ++i)
      filterChromaPel(src + i * along, across, tc, disableP, disableQ, bitDepth);
    return;
  }

  const Int beta = deblockBeta(qp + 2 * betaOffsetDiv2) * scale;
  const Int sideThreshold = (beta + (beta >> 1)) >> 3;
  const UInt groups = std::max(1u, length / 4);
  for (UInt i = 0; i < groups; ++i, src += 4 * along)
  {
    const Pel* last = src + 3 * along;
    const Int dp0 = calcDP(src, across), dq0 = calcDQ(src, across);
    const Int dp3 = calcDP(last, across), dq3 = calcDQ(last, across);
    const Int d0 = dp0 + dq0, d3 = dp3 + dq3;
    if (d0 + d3 >= beta) continue;

    const bool strong = useStrongFiltering(across, 2 * d0, beta, tc, src) &&
                        useStrongFiltering(across, 2 * d3, beta, tc, last);
    for (Int k = 0; k < 4; ++k)
      filterLumaPel(src + k * along, across, tc, strong, disableP, disableQ, 10 * tc,
                    dp0 + dp3 < sideThreshold, dq0 + dq3 < sideThreshold, bitDepth);
  }
}
