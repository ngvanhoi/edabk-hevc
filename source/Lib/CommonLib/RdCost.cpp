#include "RdCost.h"

#include <cassert>
#include <cmath>
#include <cstdlib>

Double RdCost::calcRdCost(Double numBits, Distortion distortion, DFunc eDFunc) const
{
  Double lambda = 1.0;

  switch (eDFunc)
  {
    case DF_SSE:
      assert(0);
      break;
    case DF_SAD:
      lambda = m_dLambdaMotionSAD[0];
      break;
    case DF_DEFAULT:
      lambda = m_dLambda;
      break;
    case DF_SSE_FRAME:
      lambda = m_dFrameLambda;
      break;
    default:
      assert(0);
      break;
  }

  if (eDFunc == DF_SAD)
  {
    if (m_costMode != COST_STANDARD_LOSSY)
    {
      return ((distortion * 65536.0) / lambda) + numBits;
    }
    return distortion + ((numBits * lambda) / 65536.0);
  }

  if (m_costMode != COST_STANDARD_LOSSY)
  {
    return (distortion / lambda) + numBits;
  }
  return distortion + (numBits * lambda);
}

Void RdCost::setLambda(Double dLambda, const BitDepths& /*bitDepths*/)
{
  m_dLambda             = dLambda;
  m_sqrtLambda          = std::sqrt(m_dLambda);
  m_dLambdaMotionSAD[0] = 65536.0 * m_sqrtLambda;
}

Distortion RdCost::calcSsd(Int /*bitDepth*/, CPelBuf org, CPelBuf cur)
{
  assert(org.width == cur.width && org.height == cur.height);
  Distortion sum = 0;

  for (uint32_t y = 0; y < org.height; ++y)
  {
    const Pel* orgRow = org.row(y);
    const Pel* curRow = cur.row(y);
    for (uint32_t x = 0; x < org.width; ++x)
    {
      const Intermediate_Int diff = static_cast<Intermediate_Int>(orgRow[x]) - static_cast<Intermediate_Int>(curRow[x]);
      sum += static_cast<Distortion>(diff * diff);
    }
  }
  return sum;
}

Distortion RdCost::calcSad(Int /*bitDepth*/, CPelBuf org, CPelBuf cur)
{
  assert(org.width == cur.width && org.height == cur.height);
  Distortion sum = 0;

  for (uint32_t y = 0; y < org.height; ++y)
  {
    const Pel* orgRow = org.row(y);
    const Pel* curRow = cur.row(y);
    for (uint32_t x = 0; x < org.width; ++x)
    {
      sum += static_cast<Distortion>(std::abs(orgRow[x] - curRow[x]));
    }
  }
  return sum;
}

Distortion RdCost::calcHad2x2(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur)
{
  TCoeff diff[4], m[4];
  diff[0] = piOrg[0] - piCur[0];
  diff[1] = piOrg[1] - piCur[1];
  diff[2] = piOrg[iStrideOrg] - piCur[iStrideCur];
  diff[3] = piOrg[iStrideOrg + 1] - piCur[iStrideCur + 1];

  m[0] = diff[0] + diff[2];
  m[1] = diff[1] + diff[3];
  m[2] = diff[0] - diff[2];
  m[3] = diff[1] - diff[3];

  Distortion satd = 0;
  satd += static_cast<Distortion>(std::abs(m[0] + m[1]));
  satd += static_cast<Distortion>(std::abs(m[0] - m[1]));
  satd += static_cast<Distortion>(std::abs(m[2] + m[3]));
  satd += static_cast<Distortion>(std::abs(m[2] - m[3]));
  return satd;
}

Distortion RdCost::calcHad4x4(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur)
{
  TCoeff diff[16], m[16], d[16];
  for (Int r = 0; r < 4; ++r)
  {
    const Int  k   = r * 4;
    const Pel* org = piOrg + static_cast<ptrdiff_t>(r) * iStrideOrg;
    const Pel* cur = piCur + static_cast<ptrdiff_t>(r) * iStrideCur;
    diff[k + 0]    = org[0] - cur[0];
    diff[k + 1]    = org[1] - cur[1];
    diff[k + 2]    = org[2] - cur[2];
    diff[k + 3]    = org[3] - cur[3];
  }

  m[0]  = diff[0] + diff[12];
  m[1]  = diff[1] + diff[13];
  m[2]  = diff[2] + diff[14];
  m[3]  = diff[3] + diff[15];
  m[4]  = diff[4] + diff[8];
  m[5]  = diff[5] + diff[9];
  m[6]  = diff[6] + diff[10];
  m[7]  = diff[7] + diff[11];
  m[8]  = diff[4] - diff[8];
  m[9]  = diff[5] - diff[9];
  m[10] = diff[6] - diff[10];
  m[11] = diff[7] - diff[11];
  m[12] = diff[0] - diff[12];
  m[13] = diff[1] - diff[13];
  m[14] = diff[2] - diff[14];
  m[15] = diff[3] - diff[15];

  d[0]  = m[0] + m[4];
  d[1]  = m[1] + m[5];
  d[2]  = m[2] + m[6];
  d[3]  = m[3] + m[7];
  d[4]  = m[8] + m[12];
  d[5]  = m[9] + m[13];
  d[6]  = m[10] + m[14];
  d[7]  = m[11] + m[15];
  d[8]  = m[0] - m[4];
  d[9]  = m[1] - m[5];
  d[10] = m[2] - m[6];
  d[11] = m[3] - m[7];
  d[12] = m[12] - m[8];
  d[13] = m[13] - m[9];
  d[14] = m[14] - m[10];
  d[15] = m[15] - m[11];

  m[0]  = d[0] + d[3];
  m[1]  = d[1] + d[2];
  m[2]  = d[1] - d[2];
  m[3]  = d[0] - d[3];
  m[4]  = d[4] + d[7];
  m[5]  = d[5] + d[6];
  m[6]  = d[5] - d[6];
  m[7]  = d[4] - d[7];
  m[8]  = d[8] + d[11];
  m[9]  = d[9] + d[10];
  m[10] = d[9] - d[10];
  m[11] = d[8] - d[11];
  m[12] = d[12] + d[15];
  m[13] = d[13] + d[14];
  m[14] = d[13] - d[14];
  m[15] = d[12] - d[15];

  d[0]  = m[0] + m[1];
  d[1]  = m[0] - m[1];
  d[2]  = m[2] + m[3];
  d[3]  = m[3] - m[2];
  d[4]  = m[4] + m[5];
  d[5]  = m[4] - m[5];
  d[6]  = m[6] + m[7];
  d[7]  = m[7] - m[6];
  d[8]  = m[8] + m[9];
  d[9]  = m[8] - m[9];
  d[10] = m[10] + m[11];
  d[11] = m[11] - m[10];
  d[12] = m[12] + m[13];
  d[13] = m[12] - m[13];
  d[14] = m[14] + m[15];
  d[15] = m[15] - m[14];

  Distortion satd = 0;
  for (Int k = 0; k < 16; ++k)
  {
    satd += static_cast<Distortion>(std::abs(d[k]));
  }
  return (satd + 1) >> 1;
}

Distortion RdCost::calcHad8x8(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur)
{
  TCoeff diff[64], m1[8][8], m2[8][8], m3[8][8];
  for (Int r = 0; r < 8; ++r)
  {
    const Int  k   = r * 8;
    const Pel* org = piOrg + static_cast<ptrdiff_t>(r) * iStrideOrg;
    const Pel* cur = piCur + static_cast<ptrdiff_t>(r) * iStrideCur;
    for (Int c = 0; c < 8; ++c)
    {
      diff[k + c] = org[c] - cur[c];
    }
  }

  for (Int j = 0; j < 8; ++j)
  {
    const Int jj = j << 3;
    m2[j][0]     = diff[jj] + diff[jj + 4];
    m2[j][1]     = diff[jj + 1] + diff[jj + 5];
    m2[j][2]     = diff[jj + 2] + diff[jj + 6];
    m2[j][3]     = diff[jj + 3] + diff[jj + 7];
    m2[j][4]     = diff[jj] - diff[jj + 4];
    m2[j][5]     = diff[jj + 1] - diff[jj + 5];
    m2[j][6]     = diff[jj + 2] - diff[jj + 6];
    m2[j][7]     = diff[jj + 3] - diff[jj + 7];

    m1[j][0] = m2[j][0] + m2[j][2];
    m1[j][1] = m2[j][1] + m2[j][3];
    m1[j][2] = m2[j][0] - m2[j][2];
    m1[j][3] = m2[j][1] - m2[j][3];
    m1[j][4] = m2[j][4] + m2[j][6];
    m1[j][5] = m2[j][5] + m2[j][7];
    m1[j][6] = m2[j][4] - m2[j][6];
    m1[j][7] = m2[j][5] - m2[j][7];

    m2[j][0] = m1[j][0] + m1[j][1];
    m2[j][1] = m1[j][0] - m1[j][1];
    m2[j][2] = m1[j][2] + m1[j][3];
    m2[j][3] = m1[j][2] - m1[j][3];
    m2[j][4] = m1[j][4] + m1[j][5];
    m2[j][5] = m1[j][4] - m1[j][5];
    m2[j][6] = m1[j][6] + m1[j][7];
    m2[j][7] = m1[j][6] - m1[j][7];
  }

  for (Int i = 0; i < 8; ++i)
  {
    m3[0][i] = m2[0][i] + m2[4][i];
    m3[1][i] = m2[1][i] + m2[5][i];
    m3[2][i] = m2[2][i] + m2[6][i];
    m3[3][i] = m2[3][i] + m2[7][i];
    m3[4][i] = m2[0][i] - m2[4][i];
    m3[5][i] = m2[1][i] - m2[5][i];
    m3[6][i] = m2[2][i] - m2[6][i];
    m3[7][i] = m2[3][i] - m2[7][i];

    m1[0][i] = m3[0][i] + m3[2][i];
    m1[1][i] = m3[1][i] + m3[3][i];
    m1[2][i] = m3[0][i] - m3[2][i];
    m1[3][i] = m3[1][i] - m3[3][i];
    m1[4][i] = m3[4][i] + m3[6][i];
    m1[5][i] = m3[5][i] + m3[7][i];
    m1[6][i] = m3[4][i] - m3[6][i];
    m1[7][i] = m3[5][i] - m3[7][i];

    m2[0][i] = m1[0][i] + m1[1][i];
    m2[1][i] = m1[0][i] - m1[1][i];
    m2[2][i] = m1[2][i] + m1[3][i];
    m2[3][i] = m1[2][i] - m1[3][i];
    m2[4][i] = m1[4][i] + m1[5][i];
    m2[5][i] = m1[4][i] - m1[5][i];
    m2[6][i] = m1[6][i] + m1[7][i];
    m2[7][i] = m1[6][i] - m1[7][i];
  }

  Distortion sad = 0;
  for (Int i = 0; i < 8; ++i)
  {
    for (Int j = 0; j < 8; ++j)
    {
      sad += static_cast<Distortion>(std::abs(m2[i][j]));
    }
  }
  return (sad + 2) >> 2;
}

Distortion RdCost::calcHad(Int bitDepth, CPelBuf org, CPelBuf cur)
{
  (void)bitDepth;
  assert(org.width == cur.width && org.height == cur.height);
  const uint32_t width     = org.width;
  const uint32_t height    = org.height;
  const Int      iStride0  = static_cast<Int>(org.stride);
  const Int      iStride1  = static_cast<Int>(cur.stride);
  Distortion     uiSum     = 0;

  if ((width % 8 == 0) && (height % 8 == 0))
  {
    for (uint32_t y = 0; y < height; y += 8)
    {
      const Pel* row0 = org.buf + static_cast<ptrdiff_t>(y) * iStride0;
      const Pel* row1 = cur.buf + static_cast<ptrdiff_t>(y) * iStride1;
      for (uint32_t x = 0; x < width; x += 8)
      {
        uiSum += calcHad8x8(&row0[x], &row1[x], iStride0, iStride1);
      }
    }
  }
  else if ((width % 4 == 0) && (height % 4 == 0))
  {
    for (uint32_t y = 0; y < height; y += 4)
    {
      const Pel* row0 = org.buf + static_cast<ptrdiff_t>(y) * iStride0;
      const Pel* row1 = cur.buf + static_cast<ptrdiff_t>(y) * iStride1;
      for (uint32_t x = 0; x < width; x += 4)
      {
        uiSum += calcHad4x4(&row0[x], &row1[x], iStride0, iStride1);
      }
    }
  }
  else
  {
    assert((width % 2 == 0) && (height % 2 == 0));
    for (uint32_t y = 0; y < height; y += 2)
    {
      const Pel* row0 = org.buf + static_cast<ptrdiff_t>(y) * iStride0;
      const Pel* row1 = cur.buf + static_cast<ptrdiff_t>(y) * iStride1;
      for (uint32_t x = 0; x < width; x += 2)
      {
        uiSum += calcHad2x2(&row0[x], &row1[x], iStride0, iStride1);
      }
    }
  }

  return uiSum;
}

Distortion RdCost::calcDistPart(Int bitDepth, CPelBuf cur, CPelBuf org, ComponentID compID, DFunc eDFunc) const
{
  Distortion dist = 0;
  switch (eDFunc)
  {
    case DF_DEFAULT:
    case DF_SSE:
    case DF_SSE4:
    case DF_SSE8:
    case DF_SSE16:
    case DF_SSE32:
    case DF_SSE64:
    case DF_SSE16N:
      dist = calcSsd(bitDepth, org, cur);
      break;
    case DF_SAD:
    case DF_SAD4:
    case DF_SAD8:
    case DF_SAD16:
    case DF_SAD32:
    case DF_SAD64:
    case DF_SAD16N:
    case DF_SADS:
    case DF_SADS4:
    case DF_SADS8:
    case DF_SADS16:
    case DF_SADS32:
    case DF_SADS64:
    case DF_SADS16N:
    case DF_SAD12:
    case DF_SAD24:
    case DF_SAD48:
    case DF_SADS12:
    case DF_SADS24:
    case DF_SADS48:
      dist = calcSad(bitDepth, org, cur);
      break;
    case DF_HADS:
    case DF_HADS4:
    case DF_HADS8:
    case DF_HADS16:
    case DF_HADS32:
    case DF_HADS64:
    case DF_HADS16N:
      dist = calcHad(bitDepth, org, cur);
      break;
    default:
      assert(0);
      break;
  }

  if (compID != COMPONENT_Y)
  {
    return static_cast<Distortion>(m_distortionWeight[compID] * dist);
  }
  return dist;
}
