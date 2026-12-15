#pragma once

#include "CommonLib/Quant.h"

#include <array>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

// Simulation only. Record the input before inverseBlock overwrites it. During
// replay the encoder consumes the RTL outputs for every candidate, including
// those discarded by RDO. No software transform or quantizer runs in replay.
class TuTrace
{
public:
  explicit TuTrace(CPelBuf residual)
  {
    if (!record) return;
    for (unsigned y = 0; y < residual.height; ++y)
      for (unsigned x = 0; x < residual.width; ++x)
        input[y * residual.width + x] = residual.at(x, y);
  }

  void write(const TuQuantParams& p, int qp, int effectiveQp, TCoeff sum,
             CCoeffBuf levels, CPelBuf residual) const
  {
    if (!record) return;
    static std::ofstream out("tq.vec");
    const bool dst = p.useDst && p.log2TrSize == 2 && !p.useTransformSkip;
    out << std::dec << p.log2TrSize << ' ' << p.compID << ' ' << qp << ' ' << effectiveQp << ' '
        << p.codingParameters.scanType << ' ' << p.qtCbfCtx << ' ' << p.signDataHiding << ' '
        << p.useTransformSkip << ' ' << (p.useTransformSkip && p.rotateResidual) << ' '
        << dst << ' ' << sum << '\n' << std::hex;
    for (unsigned y = 0; y < levels.height; ++y)
      for (unsigned x = 0; x < levels.width; ++x)
        out << static_cast<uint16_t>(input[y * levels.width + x]) << ' '
            << static_cast<uint16_t>(levels.at(x, y)) << ' '
            << static_cast<uint16_t>(residual.at(x, y)) << '\n';
    if (!out) throw std::runtime_error("Cannot write TQ trace");
  }

  static bool replay(CoeffBuf levels, PelBuf residual, TCoeff& sum)
  {
    static const bool enabled = std::getenv("EDABK_TQ_REPLAY") != nullptr;
    if (!enabled) return false;
    static std::ifstream in("rtl.tq");
    unsigned count;
    if (!(in >> count >> sum) || count != levels.area())
      throw std::runtime_error("Missing or misaligned RTL TU");
    for (unsigned y = 0; y < levels.height; ++y)
      for (unsigned x = 0; x < levels.width; ++x)
        if (!(in >> levels.at(x, y) >> residual.at(x, y)))
          throw std::runtime_error("Truncated RTL TU");
    return true;
  }

private:
  inline static const bool record = std::getenv("EDABK_TQ_TRACE") != nullptr;
  std::array<Pel, 32 * 32> input;
};
