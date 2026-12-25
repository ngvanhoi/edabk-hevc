#ifndef EDABK_HEVC_COMMONLIB_RDCOST_H
#define EDABK_HEVC_COMMONLIB_RDCOST_H

#include "Buffer.h"
#include "ChromaFormat.h"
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
// UltraScale+ DSP48E2 has a 27x18 two's-complement signed multiplier -> 26-bit x 17-bit unsigned ports.
inline constexpr uint32_t kDspMaxUnsignedA   = (1u << 26) - 1u;
inline constexpr uint32_t kDspMaxUnsignedB   = (1u << 17) - 1u;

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

// 17-bit unsigned mantissa (< 2^17) + barrel shift decomposition of kLambdaQ16 and kSqrtLambdaQ12
// so every rate * lambda product fits in a single 27x18-bit signed DSP48E2 (max rel error 0.00042%).
inline constexpr std::array<uint32_t, 52> kLambdaMant17 = {
  2335u,   2942u,   3706u,   4669u,   5883u,   7412u,   9339u,   11766u,  14825u,  18678u,
  23533u,  29649u,  37356u,  47065u,  59298u,  74711u,  94130u,  118596u, 74711u,  94130u,
  118597u, 74711u,  94130u,  118597u, 74711u,  94130u,  118596u, 74711u,  94130u,  118596u,
  74711u,  94130u,  118596u, 74711u,  94130u,  118596u, 74711u,  94130u,  118596u, 74711u,
  94130u,  118596u, 74711u,  94130u,  118596u, 74711u,  94130u,  118596u, 74711u,  94130u,
  118596u, 74711u,
};

inline constexpr std::array<uint8_t, 52> kLambdaShift17 = {
  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,  0u,
  0u,  0u,  0u,  0u,  0u,  1u,  1u,  1u,  2u,  2u,  2u,  3u,  3u,
  3u,  4u,  4u,  4u,  5u,  5u,  5u,  6u,  6u,  6u,  7u,  7u,  7u,
  8u,  8u,  8u,  9u,  9u,  9u,  10u, 10u, 10u, 11u, 11u, 11u, 12u,
};

inline constexpr std::array<uint32_t, 52> kSqrtLambdaMant17 = {
  773u,   868u,   974u,   1093u,   1227u,   1378u,  1546u,  1736u,  1948u,  2187u,
  2454u,  2755u,  3092u,  3471u,   3896u,   4373u,  4909u,  5510u,  6185u,  6942u,
  7792u,  8747u,  9818u,  11020u,  12370u,  13884u, 15585u, 17493u, 19636u, 22040u,
  24739u, 27769u, 31170u, 34987u,  39271u,  44080u, 49479u, 55538u, 62339u, 69973u,
  78542u, 88161u, 98957u, 111076u, 124678u, 69974u, 78543u, 88161u, 98957u, 111076u,
  124678u, 69973u,
};

inline constexpr std::array<uint8_t, 52> kSqrtLambdaShift17 = {
  0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
  0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
  0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
  0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 2u,
};

constexpr bool allFitIn17Bits(const std::array<uint32_t, 52>& arr)
{
  for (uint32_t v : arr)
  {
    if (v == 0u || v > kDspMaxUnsignedB)
    {
      return false;
    }
  }
  return true;
}
static_assert(allFitIn17Bits(kLambdaMant17), "kLambdaMant17 must fit 17-bit unsigned B-port of DSP48E2");
static_assert(allFitIn17Bits(kSqrtLambdaMant17), "kSqrtLambdaMant17 must fit 17-bit unsigned B-port of DSP48E2");

inline constexpr std::array<uint32_t, 52> kChromaWeightQ12 = {
  4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u,
  4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u, 4096u,
  4096u, 4096u, 4096u, 4096u, 5161u, 5161u, 5161u, 5161u, 5161u, 6502u, 6502u, 8192u, 8192u,
  10321u, 10321u, 13004u, 13004u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u, 16384u,
};

// round(2^((qpY - qpC) / 3) * 4096) for deltaQp = (qpY - qpC) in [-18, +18].
inline constexpr Int                      kChromaDeltaQpMin               = -18;
inline constexpr Int                      kChromaDeltaQpMax               = 18;
inline constexpr std::array<uint32_t, 37> kChromaWeightByDeltaQpQ12 = {
  64u,    81u,    102u,   128u,   161u,   203u,   256u,   323u,   406u,   512u,
  645u,   813u,   1024u,  1290u,  1625u,  2048u,  2580u,  3251u,  4096u,  5161u,
  6502u,  8192u,  10321u, 13004u, 16384u, 20643u, 26008u, 32768u, 41285u, 52016u,
  65536u, 82570u, 104032u, 131072u, 165140u, 208064u, 262144u,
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

inline uint32_t chromaWeightForQpcQ12(Int qpY, Int qpC)
{
  const Int delta = Clip3(kChromaDeltaQpMin, kChromaDeltaQpMax, qpY - qpC);
  return kChromaWeightByDeltaQpQ12[static_cast<size_t>(delta - kChromaDeltaQpMin)];
}

inline uint64_t mulLambdaQ16Dsp(uint64_t rateVal, Int qp)
{
  assert(qp >= 0 && qp <= 51);
  assert(rateVal <= kDspMaxUnsignedA);
  const uint32_t a26    = static_cast<uint32_t>(std::min<uint64_t>(rateVal, kDspMaxUnsignedA));
  const uint32_t b17    = kLambdaMant17[static_cast<size_t>(qp)];
  const uint64_t prod43 = static_cast<uint64_t>(a26) * static_cast<uint64_t>(b17);
  return prod43 << kLambdaShift17[static_cast<size_t>(qp)];
}

inline uint64_t mulSqrtLambdaQ12Dsp(uint64_t rateVal, Int qp)
{
  assert(qp >= 0 && qp <= 51);
  assert(rateVal <= kDspMaxUnsignedA);
  const uint32_t a26    = static_cast<uint32_t>(std::min<uint64_t>(rateVal, kDspMaxUnsignedA));
  const uint32_t b17    = kSqrtLambdaMant17[static_cast<size_t>(qp)];
  const uint64_t prod43 = static_cast<uint64_t>(a26) * static_cast<uint64_t>(b17);
  return prod43 << kSqrtLambdaShift17[static_cast<size_t>(qp)];
}

inline uint64_t lambdaDspQ16(Int qp)
{
  assert(qp >= 0 && qp <= 51);
  return static_cast<uint64_t>(kLambdaMant17[static_cast<size_t>(qp)]) << kLambdaShift17[static_cast<size_t>(qp)];
}

inline uint64_t calcRdCostQ16(uint32_t numBits, Distortion distortion, Int qp)
{
  return (static_cast<uint64_t>(distortion) << kLambdaShift) + mulLambdaQ16Dsp(numBits, qp);
}

inline uint64_t calcRdCostFracBitsQ16(uint64_t fracBitsQ15, Distortion distortion, Int qp)
{
  const uint64_t bitsQ8   = fracBitsQ15 >> 7;
  const uint64_t rateTerm = (mulLambdaQ16Dsp(bitsQ8, qp) + 128ull) >> 8;
  return (static_cast<uint64_t>(distortion) << kLambdaShift) + rateTerm;
}

inline uint64_t calcRmdCostQ12(Distortion had, uint32_t modeBits, Int qp)
{
  return (static_cast<uint64_t>(had) << kSqrtLambdaShift) + mulSqrtLambdaQ12Dsp(modeBits, qp);
}

inline uint64_t calcRmdCostFracBitsQ12(Distortion had, uint32_t modeFracBitsQ15, Int qp)
{
  const uint64_t rateTerm = (mulSqrtLambdaQ12Dsp(modeFracBitsQ15, qp) + 16384ull) >> 15;
  return (static_cast<uint64_t>(had) << kSqrtLambdaShift) + rateTerm;
}

inline Distortion calcWeightedSse(Int          bitDepth,
                                  CPelBuf      cur,
                                  CPelBuf      org,
                                  ComponentID  compID,
                                  Int          qp,
                                  Int          chromaQpOffset = 0,
                                  ChromaFormat chFmt          = CHROMA_420)
{
  const Distortion sse = RdCost::calcSsd(bitDepth, org, cur);
  if (compID == COMPONENT_Y)
  {
    return sse;
  }
  const uint32_t weightQ12 = (chromaQpOffset == 0 && chFmt == CHROMA_420)
                               ? chromaWeightQ12(qp)
                               : chromaWeightForQpcQ12(qp, getScaledChromaQP(qp + chromaQpOffset, chFmt));
  const uint64_t rounded =
    static_cast<uint64_t>(sse) * static_cast<uint64_t>(weightQ12) + (1ull << (kChromaWeightShift - 1u));
  return static_cast<Distortion>(rounded >> kChromaWeightShift);
}
} // namespace FixedPointRdCost

#endif
