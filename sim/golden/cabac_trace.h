#pragma once

#include "EncoderLib/BinEncoder.h"

#include <array>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <stdexcept>

// Used by the test encoder built from an isolated export of the golden tag.
// It preserves BinEncoder's state, calls and OutputBitstream.
class CabacTraceEncoder : public BinEncoder
{
public:
  explicit CabacTraceEncoder(const char* commandFile = "cabac.commands", const char* byteFile = "cabac.bytes")
    : commands(commandFile), bytes(byteFile)
  {
    if (!commands || !bytes) throw std::runtime_error("Cannot open CABAC trace files");
    commands << std::hex;
    bytes << std::hex;
  }

  void setTraceQp(int value) { qp = value; }

  void start() override
  {
    BinEncoder::start();
    Ctx expected;
    expected.init(I_SLICE, qp);
    for (unsigned i = 0; i < ContextSetCfg::NumberOfContexts; ++i)
    {
      if ((*this)[i].rawState() != expected[i].rawState())
        throw std::runtime_error("Trace requires independent All-Intra contexts at the slice QP");
    }
    command(static_cast<uint64_t>(qp));
  }

  void encodeBin(UInt value, uint16_t ctx) override
  {
    static constexpr std::array<CtxSet, 30> groups = {{
      ContextSetCfg::SplitFlag, ContextSetCfg::SkipFlag, ContextSetCfg::MergeFlag,
      ContextSetCfg::MergeIdx, ContextSetCfg::PartSize, ContextSetCfg::PredMode,
      ContextSetCfg::IntraLumaPredMode, ContextSetCfg::IntraChromaPredMode, ContextSetCfg::DeltaQp,
      ContextSetCfg::InterDir, ContextSetCfg::RefPic, ContextSetCfg::Mvd, ContextSetCfg::QtCbf,
      ContextSetCfg::TransSubdivFlag, ContextSetCfg::QtRootCbf, ContextSetCfg::SigCoeffGroup,
      ContextSetCfg::SigFlag, ContextSetCfg::CtxLastX, ContextSetCfg::CtxLastY, ContextSetCfg::OneFlag,
      ContextSetCfg::AbsFlag, ContextSetCfg::MvpIdx, ContextSetCfg::SaoMerge,
      ContextSetCfg::SaoTypeIdx, ContextSetCfg::TransformSkip, ContextSetCfg::CUTransquantBypass,
      ContextSetCfg::ExplicitRdpcmFlag, ContextSetCfg::ExplicitRdpcmDir, ContextSetCfg::CrossCompPred,
      ContextSetCfg::ChromaQpAdjFlag,
    }};
    std::size_t group = 0;
    while (group + 1 < groups.size() && ctx >= groups[group + 1].offset) ++group;
    if (ctx >= groups[group].offset + groups[group].size)
      command((1u << 13) | (value << 8) | ctx);
    else
      command((2ull << 60) | (group << 9) | (value << 8) | (ctx - groups[group].offset));
    BinEncoder::encodeBin(value, ctx);
    measure();
  }

  void encodeBinEP(UInt value) override
  {
    command((2u << 13) | (value << 8));
    BinEncoder::encodeBinEP(value);
    measure();
  }

  void encodeBinsEP(UInt value, Int count) override
  {
    command((1ull << 60) | (static_cast<uint64_t>(count) << 32) | value);
    BinEncoder::encodeBinsEP(value, count);
    measure();
  }

  void truncatedUnaryEP(UInt value, UInt maximum)
  {
    command((3ull << 60) | (static_cast<uint64_t>(maximum) << 32) | value);
    for (UInt i = 0; i < value; ++i) BinEncoder::encodeBinEP(1);
    if (value < maximum) BinEncoder::encodeBinEP(0);
    measure();
  }

  void encodeBinTrm(UInt value) override
  {
    command((3u << 13) | (value << 8));
    BinEncoder::encodeBinTrm(value);
    measure();
  }

  void align() override
  {
    command(4u << 13);
    BinEncoder::align();
  }

  void finish() override
  {
    command(5u << 13);
    BinEncoder::finish();
    OutputBitstream aligned = *m_bitIf;
    aligned.writeByteAlignment();
    const auto& payload = aligned.getByteStream();
    for (std::size_t i = 0; i < payload.size(); ++i)
      bytes << (static_cast<unsigned>(payload[i]) | (i + 1 == payload.size() ? 256u : 0u)) << '\n';
  }

  int longestPendingRun = 0;

private:
  friend class CabacSyntaxTrace;
  void command(uint64_t word) { if (!suppressBins) commands << word << '\n'; }
  void measure() { if (m_numBufferedBytes > longestPendingRun) longestPendingRun = m_numBufferedBytes; }

  int qp = std::getenv("EDABK_TRACE_QP") ? std::stoi(std::getenv("EDABK_TRACE_QP")) : 32;
  std::ofstream commands;
  std::ofstream bytes;
  bool suppressBins = false;
};

// Record a syntax token while the original C++ still generates its expected bins.
class CabacSyntaxTrace
{
public:
  explicit CabacSyntaxTrace(BinEncIf& encoder)
    : trace(dynamic_cast<CabacTraceEncoder*>(&encoder))
  {
    if (trace && !trace->suppressBins)
    {
      trace->suppressBins = true;
    }
    else trace = nullptr;
  }
  CabacSyntaxTrace(BinEncIf& encoder, uint64_t word) : CabacSyntaxTrace(encoder) { send(word); }
  explicit operator bool() const { return trace != nullptr; }
  void send(uint64_t word) { if (trace) trace->commands << word << '\n'; }
  ~CabacSyntaxTrace() { if (trace) trace->suppressBins = false; }
  CabacSyntaxTrace(const CabacSyntaxTrace&) = delete;
  CabacSyntaxTrace& operator=(const CabacSyntaxTrace&) = delete;

private:
  CabacTraceEncoder* trace;
};
