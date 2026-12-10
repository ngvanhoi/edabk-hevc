/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "Rom.h"

#include <array>
#include <cassert>

namespace
{
class ScanGenerator
{
public:
  constexpr ScanGenerator(UInt blockWidth, UInt blockHeight, UInt stride, COEFF_SCAN_TYPE scanType) noexcept
    : m_blockWidth(blockWidth), m_blockHeight(blockHeight), m_stride(stride), m_scanType(scanType)
  {
  }

  constexpr UInt getCurrentX() const noexcept { return m_column; }
  constexpr UInt getCurrentY() const noexcept { return m_line; }

  constexpr UInt getNextIndex(UInt blockOffsetX, UInt blockOffsetY) noexcept
  {
    const UInt rtn = ((m_line + blockOffsetY) * m_stride) + m_column + blockOffsetX;

    switch (m_scanType)
    {
      case SCAN_DIAG:
        if ((m_column == (m_blockWidth - 1u)) || (m_line == 0u))
        {
          m_line   += m_column + 1u;
          m_column  = 0u;
          if (m_line >= m_blockHeight)
          {
            m_column += m_line - (m_blockHeight - 1u);
            m_line    = m_blockHeight - 1u;
          }
        }
        else
        {
          ++m_column;
          --m_line;
        }
        break;
      case SCAN_HOR:
        if (m_column == (m_blockWidth - 1u))
        {
          ++m_line;
          m_column = 0u;
        }
        else
        {
          ++m_column;
        }
        break;
      case SCAN_VER:
      default:
        if (m_line == (m_blockHeight - 1u))
        {
          ++m_column;
          m_line = 0u;
        }
        else
        {
          ++m_line;
        }
        break;
    }
    return rtn;
  }

private:
  UInt                  m_line   = 0u;
  UInt                  m_column = 0u;
  const UInt            m_blockWidth;
  const UInt            m_blockHeight;
  const UInt            m_stride;
  const COEFF_SCAN_TYPE m_scanType;
};

constexpr size_t computeScanTableDataSize() noexcept
{
  size_t total = 0;
  for (UInt groupTypeIndex = 0; groupTypeIndex < SCAN_NUMBER_OF_GROUP_TYPES; ++groupTypeIndex)
  {
    for (UInt scanTypeIndex = 0; scanTypeIndex < SCAN_NUMBER_OF_TYPES; ++scanTypeIndex)
    {
      for (UInt log2BlockWidth = 0; log2BlockWidth < MAX_CU_DEPTH; ++log2BlockWidth)
      {
        for (UInt log2BlockHeight = 0; log2BlockHeight < MAX_CU_DEPTH; ++log2BlockHeight)
        {
          total += static_cast<size_t>(1u << log2BlockWidth) * static_cast<size_t>(1u << log2BlockHeight);
        }
      }
    }
  }
  return total;
}

constexpr size_t kScanTableDataSize = computeScanTableDataSize();

struct ScanOrderTables
{
  std::array<UInt, kScanTableDataSize> data{};
  size_t offsets[SCAN_NUMBER_OF_GROUP_TYPES][SCAN_NUMBER_OF_TYPES][MAX_CU_DEPTH][MAX_CU_DEPTH]{};
};

constexpr ScanOrderTables buildScanOrderTables() noexcept
{
  ScanOrderTables tables{};
  size_t          cursor = 0;

  for (UInt log2BlockHeight = 0; log2BlockHeight < MAX_CU_DEPTH; ++log2BlockHeight)
  {
    for (UInt log2BlockWidth = 0; log2BlockWidth < MAX_CU_DEPTH; ++log2BlockWidth)
    {
      const UInt blockWidth  = 1u << log2BlockWidth;
      const UInt blockHeight = 1u << log2BlockHeight;
      const UInt totalValues = blockWidth * blockHeight;

      for (UInt scanTypeIndex = 0; scanTypeIndex < SCAN_NUMBER_OF_TYPES; ++scanTypeIndex)
      {
        const COEFF_SCAN_TYPE scanType = COEFF_SCAN_TYPE(scanTypeIndex);
        tables.offsets[SCAN_UNGROUPED][scanTypeIndex][log2BlockWidth][log2BlockHeight] = cursor;
        ScanGenerator fullBlockScan(blockWidth, blockHeight, blockWidth, scanType);
        for (UInt scanPosition = 0; scanPosition < totalValues; ++scanPosition)
        {
          tables.data[cursor + scanPosition] = fullBlockScan.getNextIndex(0u, 0u);
        }
        cursor += totalValues;
      }

      const UInt groupWidth     = 1u << MLS_CG_LOG2_WIDTH;
      const UInt groupHeight    = 1u << MLS_CG_LOG2_HEIGHT;
      const UInt widthInGroups  = blockWidth >> MLS_CG_LOG2_WIDTH;
      const UInt heightInGroups = blockHeight >> MLS_CG_LOG2_HEIGHT;
      const UInt groupSize      = groupWidth * groupHeight;
      const UInt totalGroups    = widthInGroups * heightInGroups;

      for (UInt scanTypeIndex = 0; scanTypeIndex < SCAN_NUMBER_OF_TYPES; ++scanTypeIndex)
      {
        const COEFF_SCAN_TYPE scanType = COEFF_SCAN_TYPE(scanTypeIndex);
        tables.offsets[SCAN_GROUPED_4x4][scanTypeIndex][log2BlockWidth][log2BlockHeight] = cursor;
        ScanGenerator fullBlockScan(widthInGroups, heightInGroups, groupWidth, scanType);
        for (UInt groupIndex = 0; groupIndex < totalGroups; ++groupIndex)
        {
          const UInt groupOffsetX    = fullBlockScan.getCurrentX() * groupWidth;
          const UInt groupOffsetY    = fullBlockScan.getCurrentY() * groupHeight;
          const UInt groupOffsetScan = groupIndex * groupSize;
          ScanGenerator groupScan(groupWidth, groupHeight, blockWidth, scanType);
          for (UInt scanPosition = 0; scanPosition < groupSize; ++scanPosition)
          {
            tables.data[cursor + groupOffsetScan + scanPosition] =
              groupScan.getNextIndex(groupOffsetX, groupOffsetY);
          }
          fullBlockScan.getNextIndex(0u, 0u);
        }
        cursor += totalValues;
      }
    }
  }
  return tables;
}

inline constexpr ScanOrderTables g_scanOrderTables = buildScanOrderTables();

static_assert(
  g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_GROUPED_4x4][SCAN_DIAG][2][2] + 0] == 0u
    && g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_GROUPED_4x4][SCAN_DIAG][2][2] + 1] == 4u
    && g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_GROUPED_4x4][SCAN_DIAG][2][2] + 2] == 1u
    && g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_GROUPED_4x4][SCAN_DIAG][2][2] + 15] == 15u
    && g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_UNGROUPED][SCAN_HOR][2][2] + 5] == 5u
    && g_scanOrderTables.data[g_scanOrderTables.offsets[SCAN_UNGROUPED][SCAN_VER][2][2] + 1] == 4u,
  "Compile-time scan order verification failed");
} // namespace

const UInt* getScanOrder(COEFF_SCAN_GROUP_TYPE groupType,
                         COEFF_SCAN_TYPE       scanType,
                         UInt                  log2BlockWidth,
                         UInt                  log2BlockHeight) noexcept
{
  assert(groupType < SCAN_NUMBER_OF_GROUP_TYPES);
  assert(scanType < SCAN_NUMBER_OF_TYPES);
  assert(log2BlockWidth < MAX_CU_DEPTH);
  assert(log2BlockHeight < MAX_CU_DEPTH);
  return &g_scanOrderTables.data[g_scanOrderTables.offsets[groupType][scanType][log2BlockWidth][log2BlockHeight]];
}

const Int g_quantScales[SCALING_LIST_REM_NUM]    = { 26214, 23302, 20560, 18396, 16384, 14564 };
const Int g_invQuantScales[SCALING_LIST_REM_NUM] = { 40, 45, 51, 57, 64, 72 };

#define DEFINE_DST4x4_MATRIX(a, b, c, d) \
{ \
  { a,  b,  c,  d }, \
  { c,  c,  0, -c }, \
  { d, -a, -c,  b }, \
  { b, -d,  c, -a }, \
}

#define DEFINE_DCT4x4_MATRIX(a, b, c) \
{ \
  { a,  a,  a,  a }, \
  { b,  c, -c, -b }, \
  { a, -a, -a,  a }, \
  { c, -b,  b, -c }, \
}

#define DEFINE_DCT8x8_MATRIX(a, b, c, d, e, f, g) \
{ \
  { a,  a,  a,  a,  a,  a,  a,  a }, \
  { d,  e,  f,  g, -g, -f, -e, -d }, \
  { b,  c, -c, -b, -b, -c,  c,  b }, \
  { e, -g, -d, -f,  f,  d,  g, -e }, \
  { a, -a, -a,  a,  a, -a, -a,  a }, \
  { f, -d,  g,  e, -e, -g,  d, -f }, \
  { c, -b,  b, -c, -c,  b, -b,  c }, \
  { g, -f,  e, -d,  d, -e,  f, -g }, \
}

#define DEFINE_DCT16x16_MATRIX(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o) \
{ \
  { a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a }, \
  { h,  i,  j,  k,  l,  m,  n,  o, -o, -n, -m, -l, -k, -j, -i, -h }, \
  { d,  e,  f,  g, -g, -f, -e, -d, -d, -e, -f, -g,  g,  f,  e,  d }, \
  { i,  l,  o, -m, -j, -h, -k, -n,  n,  k,  h,  j,  m, -o, -l, -i }, \
  { b,  c, -c, -b, -b, -c,  c,  b,  b,  c, -c, -b, -b, -c,  c,  b }, \
  { j,  o, -k, -i, -n,  l,  h,  m, -m, -h, -l,  n,  i,  k, -o, -j }, \
  { e, -g, -d, -f,  f,  d,  g, -e, -e,  g,  d,  f, -f, -d, -g,  e }, \
  { k, -m, -i,  o,  h,  n, -j, -l,  l,  j, -n, -h, -o,  i,  m, -k }, \
  { a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a }, \
  { l, -j, -n,  h, -o, -i,  m,  k, -k, -m,  i,  o, -h,  n,  j, -l }, \
  { f, -d,  g,  e, -e, -g,  d, -f, -f,  d, -g, -e,  e,  g, -d,  f }, \
  { m, -h,  l,  n, -i,  k,  o, -j,  j, -o, -k,  i, -n, -l,  h, -m }, \
  { c, -b,  b, -c, -c,  b, -b,  c,  c, -b,  b, -c, -c,  b, -b,  c }, \
  { n, -k,  h, -j,  m,  o, -l,  i, -i,  l, -o, -m,  j, -h,  k, -n }, \
  { g, -f,  e, -d,  d, -e,  f, -g, -g,  f, -e,  d, -d,  e, -f,  g }, \
  { o, -n,  m, -l,  k, -j,  i, -h,  h, -i,  j, -k,  l, -m,  n, -o }, \
}

#define DEFINE_DCT32x32_MATRIX(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u, v, w, x, y, z, A, B, C, D, E) \
{ \
  { a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a,  a }, \
  { p,  q,  r,  s,  t,  u,  v,  w,  x,  y,  z,  A,  B,  C,  D,  E, -E, -D, -C, -B, -A, -z, -y, -x, -w, -v, -u, -t, -s, -r, -q, -p }, \
  { h,  i,  j,  k,  l,  m,  n,  o, -o, -n, -m, -l, -k, -j, -i, -h, -h, -i, -j, -k, -l, -m, -n, -o,  o,  n,  m,  l,  k,  j,  i,  h }, \
  { q,  t,  w,  z,  C, -E, -B, -y, -v, -s, -p, -r, -u, -x, -A, -D,  D,  A,  x,  u,  r,  p,  s,  v,  y,  B,  E, -C, -z, -w, -t, -q }, \
  { d,  e,  f,  g, -g, -f, -e, -d, -d, -e, -f, -g,  g,  f,  e,  d,  d,  e,  f,  g, -g, -f, -e, -d, -d, -e, -f, -g,  g,  f,  e,  d }, \
  { r,  w,  B, -D, -y, -t, -p, -u, -z, -E,  A,  v,  q,  s,  x,  C, -C, -x, -s, -q, -v, -A,  E,  z,  u,  p,  t,  y,  D, -B, -w, -r }, \
  { i,  l,  o, -m, -j, -h, -k, -n,  n,  k,  h,  j,  m, -o, -l, -i, -i, -l, -o,  m,  j,  h,  k,  n, -n, -k, -h, -j, -m,  o,  l,  i }, \
  { s,  z, -D, -w, -p, -v, -C,  A,  t,  r,  y, -E, -x, -q, -u, -B,  B,  u,  q,  x,  E, -y, -r, -t, -A,  C,  v,  p,  w,  D, -z, -s }, \
  { b,  c, -c, -b, -b, -c,  c,  b,  b,  c, -c, -b, -b, -c,  c,  b,  b,  c, -c, -b, -b, -c,  c,  b,  b,  c, -c, -b, -b, -c,  c,  b }, \
  { t,  C, -y, -p, -x,  D,  u,  s,  B, -z, -q, -w,  E,  v,  r,  A, -A, -r, -v, -E,  w,  q,  z, -B, -s, -u, -D,  x,  p,  y, -C, -t }, \
  { j,  o, -k, -i, -n,  l,  h,  m, -m, -h, -l,  n,  i,  k, -o, -j, -j, -o,  k,  i,  n, -l, -h, -m,  m,  h,  l, -n, -i, -k,  o,  j }, \
  { u, -E, -t, -v,  D,  s,  w, -C, -r, -x,  B,  q,  y, -A, -p, -z,  z,  p,  A, -y, -q, -B,  x,  r,  C, -w, -s, -D,  v,  t,  E, -u }, \
  { e, -g, -d, -f,  f,  d,  g, -e, -e,  g,  d,  f, -f, -d, -g,  e,  e, -g, -d, -f,  f,  d,  g, -e, -e,  g,  d,  f, -f, -d, -g,  e }, \
  { v, -B, -p, -C,  u,  w, -A, -q, -D,  t,  x, -z, -r, -E,  s,  y, -y, -s,  E,  r,  z, -x, -t,  D,  q,  A, -w, -u,  C,  p,  B, -v }, \
  { k, -m, -i,  o,  h,  n, -j, -l,  l,  j, -n, -h, -o,  i,  m, -k, -k,  m,  i, -o, -h, -n,  j,  l, -l, -j,  n,  h,  o, -i, -m,  k }, \
  { w, -y, -u,  A,  s, -C, -q,  E,  p,  D, -r, -B,  t,  z, -v, -x,  x,  v, -z, -t,  B,  r, -D, -p, -E,  q,  C, -s, -A,  u,  y, -w }, \
  { a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a,  a, -a, -a,  a }, \
  { x, -v, -z,  t,  B, -r, -D,  p, -E, -q,  C,  s, -A, -u,  y,  w, -w, -y,  u,  A, -s, -C,  q,  E, -p,  D,  r, -B, -t,  z,  v, -x }, \
  { l, -j, -n,  h, -o, -i,  m,  k, -k, -m,  i,  o, -h,  n,  j, -l, -l,  j,  n, -h,  o,  i, -m, -k,  k,  m, -i, -o,  h, -n, -j,  l }, \
  { y, -s, -E,  r, -z, -x,  t,  D, -q,  A,  w, -u, -C,  p, -B, -v,  v,  B, -p,  C,  u, -w, -A,  q, -D, -t,  x,  z, -r,  E,  s, -y }, \
  { f, -d,  g,  e, -e, -g,  d, -f, -f,  d, -g, -e,  e,  g, -d,  f,  f, -d,  g,  e, -e, -g,  d, -f, -f,  d, -g, -e,  e,  g, -d,  f }, \
  { z, -p,  A,  y, -q,  B,  x, -r,  C,  w, -s,  D,  v, -t,  E,  u, -u, -E,  t, -v, -D,  s, -w, -C,  r, -x, -B,  q, -y, -A,  p, -z }, \
  { m, -h,  l,  n, -i,  k,  o, -j,  j, -o, -k,  i, -n, -l,  h, -m, -m,  h, -l, -n,  i, -k, -o,  j, -j,  o,  k, -i,  n,  l, -h,  m }, \
  { A, -r,  v, -E, -w,  q, -z, -B,  s, -u,  D,  x, -p,  y,  C, -t,  t, -C, -y,  p, -x, -D,  u, -s,  B,  z, -q,  w,  E, -v,  r, -A }, \
  { c, -b,  b, -c, -c,  b, -b,  c,  c, -b,  b, -c, -c,  b, -b,  c,  c, -b,  b, -c, -c,  b, -b,  c,  c, -b,  b, -c, -c,  b, -b,  c }, \
  { B, -u,  q, -x,  E,  y, -r,  t, -A, -C,  v, -p,  w, -D, -z,  s, -s,  z,  D, -w,  p, -v,  C,  A, -t,  r, -y, -E,  x, -q,  u, -B }, \
  { n, -k,  h, -j,  m,  o, -l,  i, -i,  l, -o, -m,  j, -h,  k, -n, -n,  k, -h,  j, -m, -o,  l, -i,  i, -l,  o,  m, -j,  h, -k,  n }, \
  { C, -x,  s, -q,  v, -A, -E,  z, -u,  p, -t,  y, -D, -B,  w, -r,  r, -w,  B,  D, -y,  t, -p,  u, -z,  E,  A, -v,  q, -s,  x, -C }, \
  { g, -f,  e, -d,  d, -e,  f, -g, -g,  f, -e,  d, -d,  e, -f,  g,  g, -f,  e, -d,  d, -e,  f, -g, -g,  f, -e,  d, -d,  e, -f,  g }, \
  { D, -A,  x, -u,  r, -p,  s, -v,  y, -B,  E,  C, -z,  w, -t,  q, -q,  t, -w,  z, -C, -E,  B, -y,  v, -s,  p, -r,  u, -x,  A, -D }, \
  { o, -n,  m, -l,  k, -j,  i, -h,  h, -i,  j, -k,  l, -m,  n, -o, -o,  n, -m,  l, -k,  j, -i,  h, -h,  i, -j,  k, -l,  m, -n,  o }, \
  { E, -D,  C, -B,  A, -z,  y, -x,  w, -v,  u, -t,  s, -r,  q, -p,  p, -q,  r, -s,  t, -u,  v, -w,  x, -y,  z, -A,  B, -C,  D, -E }, \
}

const TMatrixCoeff g_aiT4[TRANSFORM_NUMBER_OF_DIRECTIONS][4][4] =
{
  DEFINE_DCT4x4_MATRIX(64, 83, 36),
  DEFINE_DCT4x4_MATRIX(64, 83, 36),
};
const TMatrixCoeff g_aiT8[TRANSFORM_NUMBER_OF_DIRECTIONS][8][8] =
{
  DEFINE_DCT8x8_MATRIX(64, 83, 36, 89, 75, 50, 18),
  DEFINE_DCT8x8_MATRIX(64, 83, 36, 89, 75, 50, 18),
};
const TMatrixCoeff g_aiT16[TRANSFORM_NUMBER_OF_DIRECTIONS][16][16] =
{
  DEFINE_DCT16x16_MATRIX(64, 83, 36, 89, 75, 50, 18, 90, 87, 80, 70, 57, 43, 25, 9),
  DEFINE_DCT16x16_MATRIX(64, 83, 36, 89, 75, 50, 18, 90, 87, 80, 70, 57, 43, 25, 9),
};
const TMatrixCoeff g_aiT32[TRANSFORM_NUMBER_OF_DIRECTIONS][32][32] =
{
  DEFINE_DCT32x32_MATRIX(64, 83, 36, 89, 75, 50, 18, 90, 87, 80, 70, 57, 43, 25, 9, 90, 90, 88, 85, 82, 78, 73, 67, 61, 54, 46, 38, 31, 22, 13, 4),
  DEFINE_DCT32x32_MATRIX(64, 83, 36, 89, 75, 50, 18, 90, 87, 80, 70, 57, 43, 25, 9, 90, 90, 88, 85, 82, 78, 73, 67, 61, 54, 46, 38, 31, 22, 13, 4),
};
const TMatrixCoeff g_as_DST_MAT_4[TRANSFORM_NUMBER_OF_DIRECTIONS][4][4] =
{
  DEFINE_DST4x4_MATRIX(29, 55, 74, 84),
  DEFINE_DST4x4_MATRIX(29, 55, 74, 84),
};

#undef DEFINE_DST4x4_MATRIX
#undef DEFINE_DCT4x4_MATRIX
#undef DEFINE_DCT8x8_MATRIX
#undef DEFINE_DCT16x16_MATRIX
#undef DEFINE_DCT32x32_MATRIX

const UChar g_aucChromaScale[NUM_CHROMA_FORMAT][chromaQPMappingTableSize] =
{
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 29, 30, 31, 32, 33, 33, 34, 34, 35, 35, 36, 36, 37, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51 },
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 51, 51, 51, 51, 51, 51 },
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 51, 51, 51, 51, 51, 51 },
};

const UChar g_aucIntraModeNumFast_UseMPM[MAX_CU_DEPTH]    = { 3, 8, 8, 3, 3, 3 };
const UChar g_aucIntraModeNumFast_NotUseMPM[MAX_CU_DEPTH] = { 3, 9, 9, 4, 4, 5 };

const UInt ctxIndMap4x4[4 * 4] =
{
  0, 1, 4, 5,
  2, 3, 4, 5,
  6, 6, 8, 8,
  7, 7, 8, 8,
};

const UInt g_uiMinInGroup[LAST_SIGNIFICANT_GROUPS] = { 0, 1, 2, 3, 4, 6, 8, 12, 16, 24 };
const UInt g_uiGroupIdx[MAX_TU_SIZE] =
{
  0, 1, 2, 3, 4, 4, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7,
  8, 8, 8, 8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9,
};

const UInt g_scalingListSize[SCALING_LIST_SIZE_NUM]  = { 16, 64, 256, 1024 };
const UInt g_scalingListSizeX[SCALING_LIST_SIZE_NUM] = {  4,  8,  16,   32 };
