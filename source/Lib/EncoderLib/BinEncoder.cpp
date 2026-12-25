#include "BinEncoder.h"
#include "CommonLib/BenchCounters.h"

#include <algorithm>
#include <cassert>

void BinEncoder::start()
{
  m_uiLow            = 0;
  m_uiRange          = 510;
  m_bitsLeft         = 23;
  m_numBufferedBytes = 0;
  m_bufferedByte     = 0xff;
  m_fracBits         = 0;
}

void BinEncoder::finish()
{
  if (m_uiLow >> (32 - m_bitsLeft))
  {
    m_bitIf->write(m_bufferedByte + 1, 8);
    while (m_numBufferedBytes > 1)
    {
      m_bitIf->write(0x00, 8);
      m_numBufferedBytes--;
    }
    m_uiLow -= 1u << (32 - m_bitsLeft);
  }
  else
  {
    if (m_numBufferedBytes > 0)
    {
      m_bitIf->write(m_bufferedByte, 8);
    }
    while (m_numBufferedBytes > 1)
    {
      m_bitIf->write(0xff, 8);
      m_numBufferedBytes--;
    }
  }
  m_bitIf->write(m_uiLow >> 8, static_cast<UInt>(24 - m_bitsLeft));
}

void BinEncoder::flush()
{
  encodeBinTrm(1);
  finish();
  m_bitIf->write(1, 1);
  m_bitIf->writeAlignZero();

  start();
}

void BinEncoder::copyState(const BinEncIf& src)
{
  const BinEncoder* srcEnc = src.binEncoderPtr();
  assert(srcEnc != nullptr);
  m_uiLow            = srcEnc->m_uiLow;
  m_uiRange          = srcEnc->m_uiRange;
  m_bitsLeft         = srcEnc->m_bitsLeft;
  m_bufferedByte     = srcEnc->m_bufferedByte;
  m_numBufferedBytes = srcEnc->m_numBufferedBytes;
  m_fracBits         = srcEnc->m_fracBits;
}

void BinEncoder::resetBits()
{
  m_uiLow            = 0;
  m_bitsLeft         = 23;
  m_numBufferedBytes = 0;
  m_bufferedByte     = 0xff;
  if (m_binCountIncrement)
  {
    m_uiBinsCoded = 0;
  }
  m_fracBits &= 32767;
}

UInt BinEncoder::getNumWrittenBits() const
{
  const UInt written = m_bitIf ? m_bitIf->getNumberOfWrittenBits() : 0u;
  return written + UInt(8 * m_numBufferedBytes + 23 - m_bitsLeft);
}

void BinEncoder::encodeBin(UInt binValue, uint16_t ctxId)
{
  m_uiBinsCoded += m_binCountIncrement;
  EDABK_BENCH_INC_CABAC_CTX_BIN();

  BinProbModel& ctxModel = (*this)[ctxId];
  const UInt    uiLPS    = ctxModel.getLPS(m_uiRange);
  m_uiRange -= uiLPS;

  if (binValue != ctxModel.mps())
  {
    const Int numBits = BinProbModel::getRenormBitsLPS(uiLPS);
    m_uiLow           = (m_uiLow + m_uiRange) << numBits;
    m_uiRange         = uiLPS << numBits;
    ctxModel.updateLPS();
    m_bitsLeft -= numBits;
    testAndWriteOut();
  }
  else
  {
    ctxModel.updateMPS();

    if (m_uiRange < 256)
    {
      m_uiLow <<= 1;
      m_uiRange <<= 1;
      m_bitsLeft--;
      testAndWriteOut();
    }
  }
}

void BinEncoder::encodeBinEP(UInt binValue)
{
  m_uiBinsCoded += m_binCountIncrement;
  EDABK_BENCH_ADD_CABAC_EP_BINS(1u);

  if (m_uiRange == 256)
  {
    encodeAlignedBinsEP(binValue, 1);
    return;
  }

  m_uiLow <<= 1;
  if (binValue)
  {
    m_uiLow += m_uiRange;
  }
  m_bitsLeft--;

  testAndWriteOut();
}

void BinEncoder::encodeBinsEP(UInt binValues, Int numBins)
{
  m_uiBinsCoded += numBins & -m_binCountIncrement;
  if (numBins > 0)
  {
    EDABK_BENCH_ADD_CABAC_EP_BINS(static_cast<uint32_t>(numBins));
  }

  if (m_uiRange == 256)
  {
    encodeAlignedBinsEP(binValues, numBins);
    return;
  }

  while (numBins > 8)
  {
    numBins -= 8;
    const UInt pattern = binValues >> numBins;
    m_uiLow <<= 8;
    m_uiLow += m_uiRange * pattern;
    binValues -= pattern << numBins;
    m_bitsLeft -= 8;

    testAndWriteOut();
  }

  m_uiLow <<= numBins;
  m_uiLow += m_uiRange * binValues;
  m_bitsLeft -= numBins;

  testAndWriteOut();
}

void BinEncoder::align()
{
  m_uiRange = 256;
}

void BinEncoder::encodeAlignedBinsEP(UInt binValues, Int numBins)
{
  Int binsRemaining = numBins;
  assert(m_uiRange == 256);

  while (binsRemaining > 0)
  {
    const UInt binsToCode = std::min<UInt>(static_cast<UInt>(binsRemaining), 8u);
    const UInt binMask    = (1u << binsToCode) - 1u;
    const UInt newBins    = (binValues >> (binsRemaining - binsToCode)) & binMask;

    m_uiLow = (m_uiLow << binsToCode) + (newBins << 8);
    binsRemaining -= static_cast<Int>(binsToCode);
    m_bitsLeft    -= static_cast<Int>(binsToCode);

    testAndWriteOut();
  }
}

void BinEncoder::encodeBinTrm(UInt binValue)
{
  m_uiBinsCoded += m_binCountIncrement;
  EDABK_BENCH_INC_CABAC_TRM_BIN();
  m_uiRange -= 2;
  if (binValue)
  {
    m_uiLow += m_uiRange;
    m_uiLow <<= 7;
    m_uiRange = 2 << 7;
    m_bitsLeft -= 7;
  }
  else if (m_uiRange >= 256)
  {
    return;
  }
  else
  {
    m_uiLow <<= 1;
    m_uiRange <<= 1;
    m_bitsLeft--;
  }

  testAndWriteOut();
}

void BinEncoder::testAndWriteOut()
{
  if (m_bitsLeft < 12)
  {
    writeOut();
  }
}

void BinEncoder::writeOut()
{
  const UInt leadByte = m_uiLow >> (24 - m_bitsLeft);
  m_bitsLeft += 8;
  m_uiLow &= 0xffffffffu >> m_bitsLeft;

  if (leadByte == 0xff)
  {
    m_numBufferedBytes++;
  }
  else
  {
    if (m_numBufferedBytes > 0)
    {
      const UInt carry = leadByte >> 8;
      UInt       byte  = m_bufferedByte + carry;
      m_bufferedByte   = leadByte & 0xff;
      m_bitIf->write(byte, 8);

      byte = (0xff + carry) & 0xff;
      while (m_numBufferedBytes > 1)
      {
        m_bitIf->write(byte, 8);
        m_numBufferedBytes--;
      }
    }
    else
    {
      m_numBufferedBytes = 1;
      m_bufferedByte     = leadByte;
    }
  }
}

void BitEstimator::finish()
{
  if (m_bitIf)
  {
    m_bitIf->write(0, static_cast<UInt>(m_fracBits >> 15));
  }
  m_fracBits &= 32767;
}

UInt BitEstimator::getNumWrittenBits() const
{
  const UInt written = m_bitIf ? m_bitIf->getNumberOfWrittenBits() : 0u;
  return written + static_cast<UInt>(m_fracBits >> 15);
}

void BitEstimator::encodeBin(UInt binValue, uint16_t ctxId)
{
  m_uiBinsCoded += m_binCountIncrement;

  BinProbModel& ctxModel = (*this)[ctxId];
  m_fracBits += ctxModel.getEntropyBits(static_cast<Int>(binValue));
  ctxModel.update(static_cast<Int>(binValue));
}

void BitEstimator::encodeBinEP(UInt /*binValue*/)
{
  m_uiBinsCoded += m_binCountIncrement;
  m_fracBits += 32768;
}

void BitEstimator::encodeBinsEP(UInt /*binValues*/, Int numBins)
{
  m_uiBinsCoded += numBins & -m_binCountIncrement;
  m_fracBits += 32768 * numBins;
}

void BitEstimator::encodeBinTrm(UInt binValue)
{
  m_uiBinsCoded += m_binCountIncrement;
  m_fracBits += BinProbModel::getEntropyBitsTrm(static_cast<Int>(binValue));
}

void BitEstimator::align()
{
  m_fracBits = (m_fracBits + 32767) & (~UInt64(32767));
}
