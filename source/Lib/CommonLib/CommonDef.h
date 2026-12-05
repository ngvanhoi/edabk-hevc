/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 *
 * Copyright (c) 2010-2026, ITU/ISO/IEC
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *  * Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *  * Neither the name of the ITU/ISO/IEC nor the names of its contributors may
 *    be used to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

/** \file     CommonDef.h
    \brief    Defines constants and small in-line helper functions
*/

#ifndef __COMMONDEF__
#define __COMMONDEF__

#include <algorithm>
#include <cassert>

#include "TypeDef.h"

// ====================================================================================================================
// Common constants
// ====================================================================================================================

static const UInt   MAX_UINT   = 0xFFFFFFFFU; ///< max. value of unsigned 32-bit integer
static const Int    MAX_INT    = 2147483647;  ///< max. value of signed 32-bit integer
static const Double MAX_DOUBLE = 1.7e+308;    ///< max. value of Double-type value

// ====================================================================================================================
// Coding tool constants
// ====================================================================================================================

static const Int MAX_QP     = 51;
static const Int MAX_TLAYER = 8; ///< max number of temporal layers

static const Int MAXIMUM_INTRA_FILTERED_WIDTH  = 16;
static const Int MAXIMUM_INTRA_FILTERED_HEIGHT = 16;

static const Int COEF_REMAIN_BIN_REDUCTION = 3; ///< threshold for Golomb-Rice to TU+EG(k) transition
static const Int SBH_THRESHOLD             = 4; ///< fixed Sign Bit Hiding controlling threshold

static const Int C1FLAG_NUMBER = 8; ///< maximum number of greaterThan1 flags coded in one chunk
static const Int C2FLAG_NUMBER = 1; ///< maximum number of greaterThan2 flags coded in one chunk

static const Int MLS_GRP_NUM        = 64; ///< max number of coefficient groups
static const Int MLS_CG_LOG2_WIDTH  = 2;
static const Int MLS_CG_LOG2_HEIGHT = 2;
static const Int MLS_CG_SIZE        = 4;  ///< coefficient group size (4x4)

static const Int  FAST_UDI_MAX_RDMODE_NUM = 35; ///< max number of RD comparisons in fast-UDI loop
static const Int  NUM_INTRA_MODE          = 36;
static const Int  PLANAR_IDX              = 0;
static const Int  DC_IDX                  = 1;
static const Int  HOR_IDX                 = 10;
static const Int  VER_IDX                 = 26;
static const Int  NUM_CHROMA_MODE         = 5;
static const Int  DM_CHROMA_IDX           = 36;
static const UInt NUM_MOST_PROBABLE_MODES = 3;

static const Int MDCS_ANGLE_LIMIT    = 4;
static const Int MDCS_MAXIMUM_WIDTH  = 8;
static const Int MDCS_MAXIMUM_HEIGHT = 8;

static const Int CABAC_INIT_PRESENT_FLAG = 1;

static const Int LOSSLESS_AND_MIXED_LOSSLESS_RD_COST_TEST_QP_PRIME = 4;

static const Int RExt__GOLOMB_RICE_ADAPTATION_STATISTICS_SETS = 4;
static const Int RExt__GOLOMB_RICE_INCREMENT_DIVISOR          = 4;

static const Int MAX_CU_DEPTH                   = 6;
static const Int MAX_CU_SIZE                    = 64;
static const Int MIN_PU_SIZE                    = 4;
static const Int MAX_TU_SIZE                    = 32;
static const Int MAX_NUM_PART_IDXS_IN_CTU_WIDTH = MAX_CU_SIZE / MIN_PU_SIZE;

static const Int SCALING_LIST_REM_NUM            = 6;
static const Int QUANT_SHIFT                     = 14;
static const Int IQUANT_SHIFT                    = 6;
static const Int SCALE_BITS                      = 15;
static const Int SCALING_LIST_NUM                = MAX_NUM_COMPONENT * NUMBER_OF_PREDICTION_MODES;
static const Int SCALING_LIST_BITS               = 8;
static const Int LOG2_SCALING_LIST_NEUTRAL_VALUE = 4;

static const Int CONTEXT_STATE_BITS        = 6;
static const Int LAST_SIGNIFICANT_GROUPS   = 10;

// ====================================================================================================================
// Inline helpers
// ====================================================================================================================

template <typename T> inline T Clip3(const T minVal, const T maxVal, const T a)
{
  return std::min<T>(std::max<T>(minVal, a), maxVal);
}

template <typename T> inline T ClipBD(const T x, const Int bitDepth)
{
  return Clip3(T(0), T((1 << bitDepth) - 1), x);
}

template <typename ValueType> inline ValueType leftShift(const ValueType value, const Int shift)
{
  return (shift >= 0) ? (value << shift) : (value >> -shift);
}

template <typename ValueType> inline ValueType rightShift(const ValueType value, const Int shift)
{
  return (shift >= 0) ? (value >> shift) : (value << -shift);
}

#endif // __COMMONDEF__
