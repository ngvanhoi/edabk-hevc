/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_BITSTREAM_H
#define EDABK_HEVC_COMMONLIB_BITSTREAM_H

#include "CommonDef.h"

#include <cstddef>
#include <cstdint>
#include <vector>

class OutputBitstream
{
public:
  OutputBitstream();

  void clear();
  void write(UInt uiBits, UInt uiNumberOfBits);
  void writeAlignZero();
  void writeByteAlignment();
  void appendBytes(const uint8_t* data, size_t size);

  UInt getNumberOfWrittenBits() const
  {
    return static_cast<UInt>(m_fifo.size()) * 8u + m_numHeldBits;
  }

  UInt getNumBitsUntilByteAligned() const
  {
    return (8u - (getNumberOfWrittenBits() & 0x7u)) & 0x7u;
  }

  UInt                        getByteStreamLength() const { return static_cast<UInt>(m_fifo.size()); }
  const std::vector<uint8_t>& getByteStream() const { return m_fifo; }
  std::vector<uint8_t>&       getByteStream() { return m_fifo; }
  const std::vector<uint8_t>& getFIFO() const { return m_fifo; }
  std::vector<uint8_t>&       getFIFO() { return m_fifo; }
  Int                         countStartCodeEmulations() const;

private:
  std::vector<uint8_t> m_fifo;
  UChar                m_heldBits    = 0;
  UInt                 m_numHeldBits = 0;
};

#endif
