#pragma once

#include "CommonLib/BitStream.h"
#include "CommonLib/Contexts.h"

#include <array>
#include <cstdint>
#include <vector>

class BinEncoder;

class BinEncIf : public Ctx
{
public:
  virtual ~BinEncIf() = default;

  virtual void init(OutputBitstream* bitIf) = 0;
  virtual void uninit()               = 0;

  virtual void start()                     = 0;
  virtual void finish()                    = 0;
  virtual void flush()                     = 0;
  virtual void resetBits()                 = 0;
  virtual UInt getNumWrittenBits() const   = 0;
  virtual void copyState(const BinEncIf&)  = 0;

  virtual void encodeBin(UInt binValue, uint16_t ctxId) = 0;
  virtual void encodeBinEP(UInt binValue)               = 0;
  virtual void encodeBinsEP(UInt binValues, Int numBins) = 0;
  virtual void encodeBinTrm(UInt binValue)              = 0;
  virtual void align()                                  = 0;

  virtual UInt64 getEstFracBits() const                 = 0;
  virtual void   setBinsCoded(UInt val)                 = 0;
  virtual UInt   getBinsCoded() const                   = 0;
  virtual void   setBinCountingEnableFlag(bool enabled) = 0;
  virtual bool   isEncoding() const                     = 0;

  virtual const BinEncoder* binEncoderPtr() const { return nullptr; }

  void load(const BinEncIf& src)
  {
    copyState(src);
    Ctx::loadContexts(src);
  }

  void store(BinEncIf& dst) const
  {
    dst.load(*this);
  }

  void loadIntraDirMode(const BinEncIf& src, ChannelType chType)
  {
    copyState(src);
    Ctx::copyIntraDirMode(src, chType);
  }
};

class BinEncoder : public BinEncIf
{
public:
  BinEncoder() = default;
  ~BinEncoder() override = default;

  void init(OutputBitstream* bitIf) override { m_bitIf = bitIf; }
  void uninit() override { m_bitIf = nullptr; }

  void start() override;
  void finish() override;
  void flush() override;
  void resetBits() override;
  UInt getNumWrittenBits() const override;
  void copyState(const BinEncIf& src) override;

  void encodeBin(UInt binValue, uint16_t ctxId) override;
  void encodeBinEP(UInt binValue) override;
  void encodeBinsEP(UInt binValues, Int numBins) override;
  void encodeBinTrm(UInt binValue) override;
  void align() override;

  UInt64 getEstFracBits() const override { return m_fracBits; }
  void   setBinsCoded(UInt val) override { m_uiBinsCoded = val; }
  UInt   getBinsCoded() const override { return m_uiBinsCoded; }
  void   setBinCountingEnableFlag(bool enabled) override { m_binCountIncrement = enabled ? 1 : 0; }
  bool   isEncoding() const override { return true; }

  const BinEncoder* binEncoderPtr() const override { return this; }

protected:
  void encodeAlignedBinsEP(UInt binValues, Int numBins);
  void testAndWriteOut();
  void writeOut();

  OutputBitstream* m_bitIf            = nullptr;
  UInt       m_uiLow            = 0;
  UInt       m_uiRange          = 510;
  UInt       m_bufferedByte     = 0xff;
  Int        m_numBufferedBytes = 0;
  Int        m_bitsLeft         = 23;
  UInt       m_uiBinsCoded      = 0;
  Int        m_binCountIncrement = 0;
  UInt64     m_fracBits         = 0;
};

class BitEstimator : public BinEncoder
{
public:
  BitEstimator() = default;
  ~BitEstimator() override = default;

  void finish() override;
  UInt getNumWrittenBits() const override;

  void encodeBin(UInt binValue, uint16_t ctxId) override;
  void encodeBinEP(UInt binValue) override;
  void encodeBinsEP(UInt binValues, Int numBins) override;
  void encodeBinTrm(UInt binValue) override;
  void align() override;

  bool isEncoding() const override { return false; }
};

struct CabacRdState
{
  std::vector<std::array<BitEstimator, CI_NUM>> levels;
  BitEstimator                                  goOn;

  void resize(UInt maxTotalCuDepth)
  {
    levels.resize(static_cast<size_t>(maxTotalCuDepth) + 1u);
  }
};
