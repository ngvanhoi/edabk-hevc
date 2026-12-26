/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_FIXEDPOINTQUANT_H
#define EDABK_HEVC_COMMONLIB_FIXEDPOINTQUANT_H

#include "CommonDef.h"
#include "ContextTables.h"
#include "Quant.h"

#include <array>
#include <cstdint>

/// Precomputed static integer Q15 bit-cost tables for Intra QP (shared with fixed-point integer RDOQ and StaticRateEstimator).
struct StaticRateTable
{
  static constexpr uint32_t kNumTuSizeLevels = 4u; // log2TrSize - 2 in [0..3] => 4x4, 8x8, 16x16, 32x32
  static constexpr uint32_t kNumSigFlagCtx   = 44u;

  // RDOQ retains the slice-initial CBF costs even when mode search uses fitted prices.
  std::array<std::array<int32_t, 2>, NUM_QT_CBF_CTX_SETS * NUM_QT_CBF_CTX_PER_SET>                         quantCbpBits{};
  std::array<std::array<int32_t, 2>, NUM_QT_CBF_CTX_SETS * NUM_QT_CBF_CTX_PER_SET>                         blockCbpBits{};
  std::array<std::array<std::array<int32_t, 2>, NUM_SIG_CG_FLAG_CTX>, MAX_NUM_CHANNEL_TYPE>                sigCoeffGroupBits{};
  std::array<std::array<int32_t, 2>, kNumSigFlagCtx>                                                       sigFlagBits{};
  std::array<std::array<std::array<int32_t, LAST_SIGNIFICANT_GROUPS>, MAX_NUM_CHANNEL_TYPE>, kNumTuSizeLevels> lastXBits{};
  std::array<std::array<std::array<int32_t, LAST_SIGNIFICANT_GROUPS>, MAX_NUM_CHANNEL_TYPE>, kNumTuSizeLevels> lastYBits{};
  std::array<std::array<int32_t, 2>, NUM_ONE_FLAG_CTX>                                                     greaterOneBits{};
  std::array<std::array<int32_t, 2>, NUM_ABS_FLAG_CTX>                                                     levelAbsBits{};
  std::array<std::array<int32_t, 2>, NUM_SPLIT_FLAG_CTX>                                                   splitFlagBits{};
  std::array<int32_t, 2>                                                                                   partSizeBits{};
  std::array<int32_t, 2>                                                                                   intraLumaPredModeBits{};
  std::array<int32_t, 2>                                                                                   intraChromaPredModeBits{};
  std::array<std::array<int32_t, 2>, NUM_TRANS_SUBDIV_FLAG_CTX>                                            transSubdivFlagBits{};
  std::array<std::array<int32_t, 2>, MAX_NUM_CHANNEL_TYPE>                                                 transformSkipBits{};
  std::array<int32_t, 2>                                                                                   saoMergeBits{};
  std::array<int32_t, 2>                                                                                   saoTypeIdxBits{};

  void initForIntraQp(Int qp);
};

namespace FixedPointQuantConst
{
// Exact normalized RDOQ lambda per Q0-bit (in (err >> qBits8)^2 units), invariant over cQP.per and channel.
inline constexpr std::array<uint64_t, SCALING_LIST_REM_NUM> kRdoqLambdaPerBit = {
  5977ull, 5950ull, 5836ull, 5887ull, 5883ull, 5857ull,
};

// Exact integer SDH rdFactor = round(invQuantScale^2 * 2^(2*per) / lambda / 16), invariant over cQP.per and channel.
inline constexpr std::array<int64_t, SCALING_LIST_REM_NUM> kSdhRdFactor = {
  2807, 2820, 2875, 2850, 2852, 2865,
};
} // namespace FixedPointQuantConst

/// Quantization path selector for --mode=fast (Issue #46).
enum class FastQuantMode : uint8_t
{
  FullRdoq           = 0, // Legacy sequential quantIntRdoq (frozen RTL #17 reference)
  DirectParallelRdoq = 1, // Default: 16-wide parallel-within-CG RDOQ + rate-aware HDQ-SDH
};

/// Per-TU fixed-point quantization operator used by TrQuant::forwardBlockFixedPoint.
enum class FixedPointQuantOp : uint8_t
{
  Rdoq         = 0,
  Dzq          = 1,
  ParallelRdoq = 2,
};

/// Pure-integer, scalar fixed-point, 0-CABAC-feedback integer RDOQ for --mode=fast (Issue #12 Stage 2).
/// Frozen bit-exact contract for RTL #17 (hevc_quant_rdoq.sv).
void quantIntRdoq(const TuQuantParams&   params,
                  const StaticRateTable& rateTable,
                  CCoeffBuf              source,
                  CoeffBuf               destination,
                  TCoeff&                uiAbsSum,
                  const QpParam&         cQP);

/// Pure-integer 1-pass hard deadzone quantization (0 scratch, 0 divisions) for fast mode search (Issue #46).
void quantIntDzq(const TuQuantParams& params,
                 CCoeffBuf            source,
                 CoeffBuf             destination,
                 TCoeff&              uiAbsSum,
                 const QpParam&       cQP);

/// Parallel-within-CG 4x4 integer RDOQ with 1-pass HDQ-SDH (no intra-CG c1/c2/goRice loop, 0 divisions) (Issue #46).
void quantIntParallelRdoq(const TuQuantParams&   params,
                          const StaticRateTable& rateTable,
                          CCoeffBuf              source,
                          CoeffBuf               destination,
                          TCoeff&                uiAbsSum,
                          const QpParam&         cQP);

/// 1-step monotonic Sign-Data-Hiding parity repair after high-frequency coefficient truncation (Issue #47).
/// For each 4x4 CG with lastNZ - firstNZ >= SBH_THRESHOLD whose parity mismatches firstNZ's sign bit,
/// decrements the last |c| >= 2 in (firstNZ, lastNZ] by 1, or zeroes lastNZ if all are |c| == 1.
/// Preserves firstNZ and never increases the total coded level count. Returns updated TU absSum.
TCoeff repairSdhParityMonotonic(TCoeff*                          coeff,
                                UInt                             width,
                                UInt                             height,
                                const TUEntropyCodingParameters& codingParameters);

#endif // EDABK_HEVC_COMMONLIB_FIXEDPOINTQUANT_H
