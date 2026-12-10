/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_ROM_H
#define EDABK_HEVC_COMMONLIB_ROM_H

#include "CommonDef.h"

#include <array>

inline constexpr std::array<SChar, MAX_CU_SIZE + 1> g_aucConvertToBit = []() constexpr
{
  std::array<SChar, MAX_CU_SIZE + 1> table{};
  for (UInt i = 0; i <= static_cast<UInt>(MAX_CU_SIZE); ++i)
  {
    table[i] = -1;
  }
  SChar c = 0;
  for (Int i = 4; i <= MAX_CU_SIZE; i *= 2)
  {
    table[static_cast<size_t>(i)] = c++;
  }
  return table;
}();

static_assert(g_aucConvertToBit[0] == -1 && g_aucConvertToBit[4] == 0 && g_aucConvertToBit[8] == 1
                && g_aucConvertToBit[16] == 2 && g_aucConvertToBit[32] == 3 && g_aucConvertToBit[64] == 4,
              "Compile-time g_aucConvertToBit mapping mismatch");

const UInt* getScanOrder(COEFF_SCAN_GROUP_TYPE groupType,
                         COEFF_SCAN_TYPE       scanType,
                         UInt                  log2BlockWidth,
                         UInt                  log2BlockHeight) noexcept;

extern const Int g_quantScales[SCALING_LIST_REM_NUM];
extern const Int g_invQuantScales[SCALING_LIST_REM_NUM];

static const Int g_transformMatrixShift[TRANSFORM_NUMBER_OF_DIRECTIONS] = { 6, 6 };

extern const TMatrixCoeff g_aiT4 [TRANSFORM_NUMBER_OF_DIRECTIONS][4][4];
extern const TMatrixCoeff g_aiT8 [TRANSFORM_NUMBER_OF_DIRECTIONS][8][8];
extern const TMatrixCoeff g_aiT16[TRANSFORM_NUMBER_OF_DIRECTIONS][16][16];
extern const TMatrixCoeff g_aiT32[TRANSFORM_NUMBER_OF_DIRECTIONS][32][32];
extern const TMatrixCoeff g_as_DST_MAT_4[TRANSFORM_NUMBER_OF_DIRECTIONS][4][4];

static const Int chromaQPMappingTableSize = 58;
extern const UChar g_aucChromaScale[NUM_CHROMA_FORMAT][chromaQPMappingTableSize];

extern const UInt ctxIndMap4x4[4 * 4];
extern const UInt g_uiGroupIdx[MAX_TU_SIZE];
extern const UInt g_uiMinInGroup[LAST_SIGNIFICANT_GROUPS];

extern const UChar g_aucIntraModeNumFast_UseMPM[MAX_CU_DEPTH];
extern const UChar g_aucIntraModeNumFast_NotUseMPM[MAX_CU_DEPTH];

extern const UInt g_scalingListSize[SCALING_LIST_SIZE_NUM];
extern const UInt g_scalingListSizeX[SCALING_LIST_SIZE_NUM];

#endif
