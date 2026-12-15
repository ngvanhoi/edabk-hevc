#include "ctu_trace.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Transform.h"
#include "EncoderLib/CABACWriter.h"
#include "EncoderLib/NALWriter.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <random>

namespace
{
constexpr int kSamples = 32 * 32;

struct Dequant : Quant
{
  Dequant() { m_uiMaxTrSize = 32; }
  using Quant::dequant;
};

void cabacVectors(std::mt19937& random)
{
  CabacTraceEncoder coder;
  OutputBitstream output;
  for (int qp = 0; qp <= 51; ++qp)
  {
    output.clear();
    coder.init(&output);
    coder.setTraceQp(qp);
    coder.getCtx().init(I_SLICE, qp);
    coder.start();
    for (unsigned i = 0; i < 202; ++i)
      coder.encodeBin(random() & 1, static_cast<uint16_t>(i));
    // Exercise band wrap, signed offsets, absent classes and both merge
    // directions even on clips where the encoder never chooses band offset.
    for (int test = 0; test < 4; ++test)
    {
      SAOBlkParam block;
      const Bool enabled[3] = {true, true, true};
      const BitDepths depths{{8, 8}};
      for (int c = 0; c < 3; ++c)
      {
        auto& p = block[c];
        p.reset();
        if (test >= 2)
        {
          p.modeIdc = SAO_MODE_MERGE;
          p.typeIdc = test == 2 ? SAO_MERGE_LEFT : SAO_MERGE_ABOVE;
        }
        else
        {
          p.modeIdc = SAO_MODE_NEW;
          p.typeIdc = test == 0 ? SAO_TYPE_BO : (qp % 4);
          p.typeAuxInfo = test == 0 ? (30 + c) % 32 : 0;
          const int values[] = {7, 0, -1, -7};
          for (int i = 0; i < 4; ++i)
          {
            const int idx = test == 0 ? (p.typeAuxInfo+i)%32 : i+(i>=2);
            p.offset[idx] = values[i];
          }
        }
      }
      CABACWriter writer(coder);
      CabacSyntaxTrace trace(coder);
      traceSao(trace, block, enabled, true, true, false);
      writer.codeSAOBlkParam(block, depths, enabled, true, true);
    }
    for (unsigned sao = 0; sao < 3; ++sao)
    {
      const CabacSyntaxTrace trace(coder, (5ull << 60) | sao);
      coder.encodeBin(sao != 0, ContextSetCfg::SaoTypeIdx());
      if (sao != 0) coder.encodeBinEP(sao == 2);
    }
    for (unsigned rice = 0; rice <= 4; ++rice)
    {
      const unsigned threshold = 3u << rice;
      for (unsigned symbol : {0u, threshold - 1u, threshold, threshold + 1u, 32767u})
      {
        const CabacSyntaxTrace trace(coder, (4ull << 60) | (uint64_t(rice) << 32) | symbol);
        if (symbol < threshold)
        {
          const unsigned n = (symbol >> rice) + 1u;
          coder.encodeBinsEP((1u << n) - 2, n);
          coder.encodeBinsEP(symbol & ((1u << rice) - 1), rice);
        }
        else
        {
          unsigned n = rice;
          unsigned tail = symbol - threshold;
          while (tail >= (1u << n)) tail -= 1u << n++;
          const unsigned prefix = 4 + n - rice;
          coder.encodeBinsEP((1u << prefix) - 2u, prefix);
          coder.encodeBinsEP(tail, n);
        }
      }
    }
    for (int i = 0; i < 1400; ++i)
    {
      const unsigned choices = random();
      if (choices % 11 == 0)
      {
        const unsigned count = random() % 32 + 1;
        coder.encodeBinsEP(static_cast<unsigned>(random()) >> (32 - count), static_cast<int>(count));
      }
      else if (choices % 17 == 0) coder.encodeBinTrm(0);
      else if (choices % 7 == 0) coder.truncatedUnaryEP(random() % 8, 7);
      else if (choices % 5 == 0) coder.encodeBinEP(random() & 1);
      else coder.encodeBin(random() & 1, static_cast<uint16_t>(random() % 202));
    }
    if (qp == 32)
    {
      coder.align();
      // Force a run of outstanding 0xff bytes that exceeds the descriptor FIFO.
      for (int i = 0; i < 96; ++i) coder.encodeBinsEP(0xffffffffu, 32);
      coder.encodeBinsEP(0, 32);
    }
    coder.encodeBinTrm(1);
    coder.finish();
  }
  if (coder.longestPendingRun < 128) throw std::runtime_error("Long CABAC byte run not covered");
  std::cout << "CABAC: 52 QPs, longest pending byte run " << coder.longestPendingRun << '\n';
}

template<class Input, class Output>
void pairs(std::ostream& out, const Input& input, const Output& output, unsigned count)
{
  for (unsigned i = 0; i < count; ++i)
    out << std::hex << static_cast<uint16_t>(input[i]) << ' ' << static_cast<uint16_t>(output[i]) << '\n';
  out << std::dec;
}

void transformVectors(std::mt19937& random)
{
  std::ofstream transform("transform.vec"), dequant("dequant.vec"), rdoq("rdoq.vec");
  std::ofstream tq("tq.vec");
  Dequant dq;
  unsigned blocks = 0;
  for (int qp = 0; qp <= 51; ++qp)
  {
    StaticRateTable rates;
    rates.initForIntraQp(qp);
    for (unsigned log2Size = 2; log2Size <= 5; ++log2Size)
    {
      const unsigned size = 1u << log2Size;
      const unsigned count = size * size;
      const unsigned modes = log2Size == 2 ? 4 : 3;
      for (unsigned mode = 0; mode < modes; ++mode)
      {
        const bool dst = mode == 3;
        const bool skip = mode == 1 || mode == 2;
        const bool rotate = mode == 2;
        std::array<Pel, kSamples> input{}, output{};
        std::array<TCoeff, kSamples> coeff{}, levels{}, dequantized{};
        for (unsigned i = 0; i < count; ++i)
        {
          switch ((qp + mode) % 6)
          {
            case 0: input[i] = 0; break;
            case 1: input[i] = i == count / 3 ? -255 : 0; break;
            case 2: input[i] = (i & 1) ? 255 : -255; break;
            case 3: input[i] = (i / size & 1) ? -255 : 255; break;
            default: input[i] = static_cast<Pel>(static_cast<int>(random() % 511) - 255); break;
          }
        }

        const int shift = 7 - static_cast<int>(log2Size);
        CPelBuf residual(input.data(), size, size, size);
        CoeffBuf transformed(coeff.data(), size, size, size);
        if (skip) forwardTransformSkip(residual, transformed, shift, rotate);
        else forwardTransform2D(8, dst, residual, transformed, 15);
        transform << log2Size << " 0 " << dst << ' ' << skip << ' ' << rotate << '\n';
        pairs(transform, input, coeff, count);

        TuQuantParams params;
        params.log2TrSize = log2Size;
        params.useTransformSkip = skip;
        params.compID = dst ? COMPONENT_Y : static_cast<ComponentID>((qp + mode) % 3);
        params.signDataHiding = (qp % 5) != 1;
        params.qtCbfCtx = isChroma(params.compID) ? qp % 4 : qp % 2;
        const int chromaOffset = (qp % 7) - 3;
        const auto scan = log2Size <= 3 ? static_cast<COEFF_SCAN_TYPE>(qp % 3) : SCAN_DIAG;
        getTUEntropyCodingParameters(params.codingParameters, size, size, params.compID, scan, false);
        const QpParam effectiveQp(qp, toChannelType(params.compID), 0, chromaOffset, CHROMA_420);
        CoeffBuf quantized(levels.data(), size, size, size);
        TCoeff absSum = 0;
        quantIntRdoq(params, rates, transformed, quantized, absSum, effectiveQp);
        auto writeQuant = [&] {
          rdoq << log2Size << ' ' << params.compID << ' ' << qp << ' ' << chromaOffset << ' '
               << scan << ' ' << params.qtCbfCtx << ' ' << params.signDataHiding << ' ' << skip
               << ' ' << absSum << ' ' << effectiveQp.Qp << '\n';
          for (unsigned i = 0; i < count; ++i)
            rdoq << std::hex << static_cast<uint32_t>(coeff[i]) << ' '
                 << static_cast<uint16_t>(levels[i]) << '\n';
          rdoq << std::dec;
        };
        writeQuant();

        CoeffBuf restored(dequantized.data(), size, size, size);
        dq.dequant(params, quantized, restored, effectiveQp);
        dequant << log2Size << ' ' << effectiveQp.Qp << '\n';
        pairs(dequant, levels, dequantized, count);
        PelBuf inverse(output.data(), size, size, size);
        if (skip) inverseTransformSkip(restored, inverse, shift, rotate);
        else inverseTransform2D(8, dst, restored, inverse, 15);
        transform << log2Size << " 1 " << dst << ' ' << skip << ' ' << rotate << '\n';
        pairs(transform, dequantized, output, count);

        tq << log2Size << ' ' << params.compID << ' ' << qp << ' ' << effectiveQp.Qp << ' '
           << scan << ' ' << params.qtCbfCtx << ' ' << params.signDataHiding << ' ' << skip << ' '
           << rotate << ' ' << dst << ' ' << absSum << '\n';
        for (unsigned i = 0; i < count; ++i)
          tq << std::hex << static_cast<uint16_t>(input[i]) << ' ' << static_cast<uint16_t>(levels[i])
             << ' ' << static_cast<uint16_t>(output[i]) << '\n';
        tq << std::dec;

        // Saturation and negative-product rounding are independent of encoder decisions.
        levels[0] = -32768;
        levels[1] = 32767;
        levels[2] = -1;
        levels[3] = 1;
        dq.dequant(params, quantized, restored, effectiveQp);
        dequant << log2Size << ' ' << effectiveQp.Qp << '\n';
        pairs(dequant, levels, dequantized, count);
        if (mode == 0)
        {
          // Isolate quantizer saturation and sparse-group pruning. These are
          // signed 32-bit transform-domain stimuli, not camera residuals.
          for (unsigned i = 0; i < count; ++i)
            coeff[i] = (i % 13 == 0) ? (int(i * 137 + qp * 7) % 4096) - 2048 : 0;
          coeff[0] = -1000000;
          coeff[count - 1] = 1000000;
          quantIntRdoq(params, rates, transformed, quantized, absSum, effectiveQp);
          writeQuant();
        }
        ++blocks;
      }
    }
  }
  std::cout << "Transform: " << 2 * blocks << " TUs; dequant: " << 2 * blocks
            << " TUs; RDOQ: " << blocks + 52*4 << " TUs\n";
}

void escapeVectors(std::mt19937& random)
{
  std::ofstream input("escape.input"), expected("escape.bytes");
  input << std::hex;
  expected << std::hex;
  for (unsigned i = 0; i < 64; ++i)
  {
    std::vector<uint8_t> rbsp(i == 0 ? 1 : 2 + random() % 80);
    for (auto& byte : rbsp) byte = static_cast<uint8_t>(random() % 7);
    if (i % 2 == 0) rbsp.back() = 0;
    if (i % 3 == 1) rbsp.insert(rbsp.end(), {0, 0, 0, 0, 1, 0, 0, 2, 0, 0, 3});
    const unsigned pad = i % 5;
    for (std::size_t j = 0; j < rbsp.size(); ++j)
      input << unsigned(rbsp[j]) << ' ' << (j + 1 == rbsp.size()) << ' ' << pad << '\n';
    auto nalu = writeNaluContent(NAL_UNIT_CODED_SLICE_IDR_W_RADL, rbsp).nalUnitData;
    for (unsigned j = 0; j < pad; ++j) nalu.insert(nalu.end(), {0, 0, 3});
    for (std::size_t j = 2; j < nalu.size(); ++j)
      expected << (unsigned(nalu[j]) | (j + 1 == nalu.size() ? 256u : 0u)) << '\n';
  }
}
} // namespace

int main(int argc, char** argv)
{
  if (argc != 2) return 2;
  std::mt19937 random(static_cast<unsigned>(std::stoul(argv[1])));
  cabacVectors(random);
  transformVectors(random);
  escapeVectors(random);
}
