#ifndef EDABK_HEVC_COMMONLIB_RDCOST_H
#define EDABK_HEVC_COMMONLIB_RDCOST_H

#include "Buffer.h"
#include "CommonDef.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <limits>

class RdCost
{
protected:
  CostMode                              m_costMode         = COST_STANDARD_LOSSY;
  std::array<Double, MAX_NUM_COMPONENT> m_distortionWeight = { 1.0, 1.0, 1.0 };
  Double                                m_dLambda          = 0.0;
  Double                                m_sqrtLambda       = 0.0;
  std::array<Double, 2>                 m_dLambdaMotionSAD = { 0.0, 0.0 };
  Double                                m_dFrameLambda     = 0.0;

public:
  RdCost()          = default;
  virtual ~RdCost() = default;

  Double calcRdCost(Double numBits, Distortion distortion, DFunc eDFunc = DF_DEFAULT) const;

  Void   setDistortionWeight(const ComponentID compID, const Double distortionWeight) { m_distortionWeight[compID] = distortionWeight; }
  Void   setLambda(Double dLambda, const BitDepths& bitDepths);
  Void   setFrameLambda(Double dLambda) { m_dFrameLambda = dLambda; }

  Double getSqrtLambda() const { return m_sqrtLambda; }
  Void   setCostMode(CostMode m) { m_costMode = m; }

  static Distortion calcSsd(Int bitDepth, CPelBuf org, CPelBuf cur);
  static Distortion calcSad(Int bitDepth, CPelBuf org, CPelBuf cur);
  static Distortion calcHad2x2(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad4x4(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad8x8(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad(Int bitDepth, CPelBuf org, CPelBuf cur);

  Distortion calcDistPart(Int bitDepth, CPelBuf cur, CPelBuf org, ComponentID compID, DFunc eDFunc = DF_SSE) const;
};

namespace FixedPointRdCost
{
inline constexpr uint64_t kMaxCost           = std::numeric_limits<uint64_t>::max();
inline constexpr uint32_t kLambdaShift       = 16u;
inline constexpr uint32_t kSqrtLambdaShift   = 12u;
inline constexpr uint32_t kChromaWeightShift = 12u;

inline constexpr std::array<uint64_t, 52> kLambdaQ16 = {
  2335ull,      2942ull,      3706ull,      4669ull,      5883ull,      7412ull,      9339ull,      11766ull,
  14825ull,     18678ull,     23533ull,     29649ull,     37356ull,     47065ull,     59298ull,     74711ull,
  94130ull,     118596ull,    149422ull,    188260ull,    237193ull,    298844ull,    376520ull,    474386ull,
  597688ull,    753040ull,    948771ull,    1195377ull,   1506080ull,   1897542ull,   2390753ull,   3012160ull,
  3795084ull,   4781507ull,   6024321ull,   7590169ull,   9563013ull,   12048642ull,  15180337ull,  19126026ull,
  24097283ull,  30360674ull,  38252052ull,  48194566ull,  60721348ull,  76504105ull,  96389132ull,  121442697ull,
  153008210ull, 192778264ull, 242885393ull, 306016420ull,
};

inline constexpr std::array<uint32_t, 52> kSqrtLambdaQ12 = {
  773u,    868u,    974u,    1093u,   1227u,   1378u,   1546u,   1736u,   1948u,   2187u,   2454u,   2755u,   3092u,
  3471u,   3896u,   4373u,   4909u,   5510u,   6185u,   6942u,   7792u,   8747u,   9818u,   11020u,  12370u,  13884u,
  15585u,  17493u,  19636u,  22040u,  24739u,  27769u,  31170u,  34987u,  39271u,  44080u,  49479u,  55538u,  62339u,
  69973u,  78542u,  88161u,  98957u,  111076u, 124678u, 139947u, 157085u, 176322u, 197914u, 222151u, 249356u, 279893u,
};

inline constexpr std::array<uint32_t, 52> kChromaWeightQ12 = {
  4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u,
  4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u,
  4096u, 4096u, 4096u, 4096u, 5161u, 5161u, 5161u, 5161u, 5161u, 6502u, 6502u, 8192u, 8192u,
  10321u, 10321u, 13004u, 13004u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u,
};

inline uint64_t lambdaQ16(Int qp)
{
  assert(qp >= 0 && qp <= 51);
  return kLambdaQ16[static_cast<size_t>(qp)];
}

inline uint32_t sqrtLambdaQ12(Int qp)
{
  assert(qp >= 0 && qp <= 51);
  return kSqrtLambdaQ12[static_cast<size_t>(qp)];
}

inline uint32_t chromaWeightQ12(Int qp)
{
  assert(qp >= 0 && qp <= 51);
  return kChromaWeightQ12[static_cast<size_t>(qp)];
}

inline uint64_t calcRdCostQ16(uint32_t numBits, Distortion distortion, Int qp)
{
  return (static_cast<uint64_t>(distortion) << kLambdaShift) + static_cast<uint64_t>(numBits) * lambdaQ16(qp);
}

inline uint64_t calcRdCostFracBitsQ16(uint64_t fracBitsQ15, Distortion distortion, Int qp)
{
  const uint64_t bitsQ8   = fracBitsQ15 >> 7;
  const uint64_t rateTerm = (bitsQ8 * lambdaQ16(qp) + 128ull) >> 8;
  return (static_cast<uint64_t>(distortion) << kLambdaShift) + rateTerm;
}

inline uint64_t calcRmdCostQ12(Distortion had, uint32_t modeBits, Int qp)
{
  return (static_cast<uint64_t>(had) << kSqrtLambdaShift) + static_cast<uint64_t>(modeBits) * static_cast<uint64_t>(sqrtLambdaQ12(qp));
}

inline uint64_t calcRmdCostFracBitsQ12(Distortion had, uint32_t modeFracBitsQ15, Int qp)
{
  const uint64_t rateTerm =
    (static_cast<uint64_t>(modeFracBitsQ15) * static_cast<uint64_t>(sqrtLambdaQ12(qp)) + 16384ull) >> 15;
  return (static_cast<uint64_t>(had) << kSqrtLambdaShift) + rateTerm;
}

inline Distortion calcWeightedSse(Int bitDepth, CPelBuf cur, CPelBuf org, ComponentID compID, Int qp)
{
  const Distortion sse = RdCost::calcSsd(bitDepth, org, cur);
  if (compID == COMPONENT_Y)
  {
    return sse;
  }
  const uint64_t rounded =
    static_cast<uint64_t>(sse) * static_cast<uint64_t>(chromaWeightQ12(qp)) + (1ull << (kChromaWeightShift - 1u));
  return static_cast<Distortion>(rounded >> kChromaWeightShift);
}
} // namespace FixedPointRdCost

#endif
