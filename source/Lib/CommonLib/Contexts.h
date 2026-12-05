#pragma once

#include "CommonDef.h"

#include <array>
#include <cassert>
#include <cstdint>

class BinProbModel
{
public:
  static constexpr UInt TotalStates = (1u << CONTEXT_STATE_BITS) * 2u;

  BinProbModel() = default;

  void init(Int qp, uint8_t initValue);

  UChar state() const { return static_cast<UChar>(m_state >> 1); }
  UChar mps() const { return static_cast<UChar>(m_state & 1u); }
  UChar rawState() const { return m_state; }

  void updateLPS() { m_state = s_nextStateLps[m_state]; }
  void updateMPS() { m_state = s_nextStateMps[m_state]; }
  void update(Int binVal) { m_state = s_nextState[m_state][binVal & 1]; }

  Int getEntropyBits(Int binVal) const { return s_entropyBits[m_state ^ (binVal & 1)]; }
  static Int getEntropyBitsTrm(Int binVal) { return s_entropyBits[126 ^ (binVal & 1)]; }

  UChar getLPS(UInt range) const { return s_lpsTable[state()][(range >> 6) & 3u]; }
  static Int getRenormBitsLPS(UInt lpsRange) { return s_renormTable[lpsRange >> 3]; }

private:
  UChar m_state = 0;

  static const UChar s_lpsTable[1u << CONTEXT_STATE_BITS][4];
  static const UChar s_renormTable[32];
  static const UChar s_nextStateMps[TotalStates];
  static const UChar s_nextStateLps[TotalStates];
  static const std::array<std::array<UChar, 2>, TotalStates> s_nextState;
  static const Int   s_entropyBits[TotalStates];
};

struct CtxSet
{
  uint16_t offset = 0;
  uint16_t size   = 0;

  constexpr CtxSet(uint16_t o, uint16_t s) : offset(o), size(s) {}

  constexpr uint16_t operator()() const { return offset; }
  uint16_t operator()(uint16_t inc) const
  {
    assert(inc < size);
    return static_cast<uint16_t>(offset + inc);
  }
};

struct ContextSetCfg
{
  static constexpr CtxSet SplitFlag            { 0,                                                       3  };
  static constexpr CtxSet SkipFlag             { SplitFlag.offset + SplitFlag.size,                       3  };
  static constexpr CtxSet MergeFlag            { SkipFlag.offset + SkipFlag.size,                         1  };
  static constexpr CtxSet MergeIdx             { MergeFlag.offset + MergeFlag.size,                       1  };
  static constexpr CtxSet PartSize             { MergeIdx.offset + MergeIdx.size,                         4  };
  static constexpr CtxSet PredMode             { PartSize.offset + PartSize.size,                         1  };
  static constexpr CtxSet IntraLumaPredMode    { PredMode.offset + PredMode.size,                         1  };
  static constexpr CtxSet IntraChromaPredMode  { IntraLumaPredMode.offset + IntraLumaPredMode.size,       2  };
  static constexpr CtxSet DeltaQp              { IntraChromaPredMode.offset + IntraChromaPredMode.size,   3  };
  static constexpr CtxSet InterDir             { DeltaQp.offset + DeltaQp.size,                           5  };
  static constexpr CtxSet RefPic               { InterDir.offset + InterDir.size,                         2  };
  static constexpr CtxSet Mvd                  { RefPic.offset + RefPic.size,                             2  };
  static constexpr CtxSet QtCbf                { Mvd.offset + Mvd.size,                                   10 };
  static constexpr CtxSet TransSubdivFlag      { QtCbf.offset + QtCbf.size,                               3  };
  static constexpr CtxSet QtRootCbf            { TransSubdivFlag.offset + TransSubdivFlag.size,           1  };
  static constexpr CtxSet SigCoeffGroup        { QtRootCbf.offset + QtRootCbf.size,                       4  };
  static constexpr CtxSet SigFlag              { SigCoeffGroup.offset + SigCoeffGroup.size,               44 };
  static constexpr CtxSet CtxLastX             { SigFlag.offset + SigFlag.size,                           30 };
  static constexpr CtxSet CtxLastY             { CtxLastX.offset + CtxLastX.size,                         30 };
  static constexpr CtxSet OneFlag              { CtxLastY.offset + CtxLastY.size,                         24 };
  static constexpr CtxSet AbsFlag              { OneFlag.offset + OneFlag.size,                           6  };
  static constexpr CtxSet MvpIdx               { AbsFlag.offset + AbsFlag.size,                           1  };
  static constexpr CtxSet SaoMerge             { MvpIdx.offset + MvpIdx.size,                             1  };
  static constexpr CtxSet SaoTypeIdx           { SaoMerge.offset + SaoMerge.size,                         1  };
  static constexpr CtxSet TransformSkip        { SaoTypeIdx.offset + SaoTypeIdx.size,                     2  };
  static constexpr CtxSet CUTransquantBypass   { TransformSkip.offset + TransformSkip.size,               1  };
  static constexpr CtxSet ExplicitRdpcmFlag    { CUTransquantBypass.offset + CUTransquantBypass.size,     2  };
  static constexpr CtxSet ExplicitRdpcmDir     { ExplicitRdpcmFlag.offset + ExplicitRdpcmFlag.size,       2  };
  static constexpr CtxSet CrossCompPred        { ExplicitRdpcmDir.offset + ExplicitRdpcmDir.size,         10 };
  static constexpr CtxSet ChromaQpAdjFlag      { CrossCompPred.offset + CrossCompPred.size,               1  };
  static constexpr CtxSet ChromaQpAdjIdc       { ChromaQpAdjFlag.offset + ChromaQpAdjFlag.size,           1  };

  static constexpr uint16_t NumberOfContexts = ChromaQpAdjIdc.offset + ChromaQpAdjIdc.size;
};

class Ctx
{
public:
  Ctx() = default;

  void init(SliceType sliceType, Int qp);
  void loadContexts(const Ctx& src);
  void copyIntraDirMode(const Ctx& src, ChannelType chType);

  BinProbModel&       operator[](uint16_t ctxId) { return m_ctxModels[ctxId]; }
  const BinProbModel& operator[](uint16_t ctxId) const { return m_ctxModels[ctxId]; }

  BinProbModel*       data() { return m_ctxModels.data(); }
  const BinProbModel* data() const { return m_ctxModels.data(); }

  UInt& grAdaptStat(UInt idx) { return m_grAdaptStats[idx]; }
  UInt  grAdaptStat(UInt idx) const { return m_grAdaptStats[idx]; }

  const Ctx& getCtx() const { return *this; }
  Ctx&       getCtx() { return *this; }

private:
  std::array<BinProbModel, ContextSetCfg::NumberOfContexts>           m_ctxModels{};
  std::array<UInt, RExt__GOLOMB_RICE_ADAPTATION_STATISTICS_SETS>      m_grAdaptStats{};
};
