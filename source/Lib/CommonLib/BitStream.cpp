/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "BitStream.h"

#include <cassert>

OutputBitstream::OutputBitstream()
{
  clear();
}

void OutputBitstream::clear()
{
  m_fifo.clear();
  m_heldBits    = 0;
  m_numHeldBits = 0;
}

void OutputBitstream::write(UInt uiBits, UInt uiNumberOfBits)
{
  assert(uiNumberOfBits <= 32);
  assert(uiNumberOfBits == 32 || (uiBits & (~0u << uiNumberOfBits)) == 0);

  const UInt  numTotalBits     = uiNumberOfBits + m_numHeldBits;
  const UInt  nextNumHeldBits  = numTotalBits & 0x7u;
  const UChar nextHeldBits     = static_cast<UChar>(uiBits << (8u - nextNumHeldBits));

  if ((numTotalBits >> 3) == 0u)
  {
    m_heldBits    = static_cast<UChar>(m_heldBits | nextHeldBits);
    m_numHeldBits = nextNumHeldBits;
    return;
  }

  const UInt topword   = (uiNumberOfBits - nextNumHeldBits) & ~7u;
  const UInt writeBits = (static_cast<UInt64>(m_heldBits) << topword) | (uiBits >> nextNumHeldBits);

  switch (numTotalBits >> 3)
  {
  case 4: m_fifo.push_back(static_cast<uint8_t>(writeBits >> 24)); /* fall through */
  case 3: m_fifo.push_back(static_cast<uint8_t>(writeBits >> 16)); /* fall through */
  case 2: m_fifo.push_back(static_cast<uint8_t>(writeBits >> 8)); /* fall through */
  case 1: m_fifo.push_back(static_cast<uint8_t>(writeBits)); break;
  default: break;
  }

  m_heldBits    = nextHeldBits;
  m_numHeldBits = nextNumHeldBits;
}

void OutputBitstream::writeAlignZero()
{
  if (m_numHeldBits == 0)
  {
    return;
  }
  m_fifo.push_back(m_heldBits);
  m_heldBits    = 0;
  m_numHeldBits = 0;
}

void OutputBitstream::writeByteAlignment()
{
  write(1u, 1u);
  writeAlignZero();
}

void OutputBitstream::appendBytes(const uint8_t* data, size_t size)
{
  if (data == nullptr || size == 0)
  {
    return;
  }
  if (m_numHeldBits == 0)
  {
    m_fifo.insert(m_fifo.end(), data, data + size);
    return;
  }
  for (size_t i = 0; i < size; ++i)
  {
    write(static_cast<UInt>(data[i]), 8u);
  }
}

Int OutputBitstream::countStartCodeEmulations() const
{
  Int cnt = 0;
  for (size_t i = 0; i + 2 < m_fifo.size(); ++i)
  {
    if (m_fifo[i] == 0x00u && m_fifo[i + 1] == 0x00u && m_fifo[i + 2] <= 0x03u)
    {
      ++cnt;
      i += 1;
    }
  }
  return cnt;
}
