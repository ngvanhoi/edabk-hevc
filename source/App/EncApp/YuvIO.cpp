/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "YuvIO.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>

namespace
{
constexpr Int      kMaxSupportedYuvDim         = 16384;
constexpr uint64_t kMaxSupportedYuvLumaSamples = 35651584ull;

bool isValidYuvDimensions(Int width, Int height)
{
  return width > 0 && height > 0 && (width & 1) == 0 && (height & 1) == 0
      && width <= kMaxSupportedYuvDim && height <= kMaxSupportedYuvDim
      && (static_cast<uint64_t>(width) * static_cast<uint64_t>(height)) <= kMaxSupportedYuvLumaSamples;
}
} // namespace

bool YuvFrameReader::open(const std::string& path, Int width, Int height, Int frameSkip)
{
  m_file.close();
  if (!isValidYuvDimensions(width, height) || frameSkip < 0)
  {
    return false;
  }
  m_file.open(path, std::ios::binary);
  if (!m_file)
  {
    return false;
  }

  m_width  = width;
  m_height = height;

  const uint64_t ySize64    = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
  const uint64_t uvSize64   = static_cast<uint64_t>(width / 2) * static_cast<uint64_t>(height / 2);
  const uint64_t frameBytes = ySize64 + 2u * uvSize64;
  const size_t   ySize      = static_cast<size_t>(ySize64);
  const size_t   uvSize     = static_cast<size_t>(uvSize64);
  m_byteScratch.resize(ySize);
  m_planeY.resize(ySize);
  m_planeU.resize(uvSize);
  m_planeV.resize(uvSize);

  if (frameSkip > 0)
  {
    const uint64_t maxOff = static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max());
    const uint64_t skip64 = static_cast<uint64_t>(frameSkip);
    if (frameBytes == 0u || skip64 > maxOff / frameBytes)
    {
      m_file.close();
      return false;
    }
    const std::streamoff offset = static_cast<std::streamoff>(skip64 * frameBytes);
    m_file.seekg(offset, std::ios::beg);
    if (!m_file)
    {
      return false;
    }
  }
  return true;
}

bool YuvFrameReader::readNextFrame()
{
  auto readPlane = [&](std::vector<Pel>& dst, size_t count) -> bool {
    m_file.read(reinterpret_cast<char*>(m_byteScratch.data()), static_cast<std::streamsize>(count));
    if (!m_file)
    {
      return false;
    }
    for (size_t i = 0; i < count; ++i)
    {
      dst[i] = static_cast<Pel>(m_byteScratch[i]);
    }
    return true;
  };

  return readPlane(m_planeY, m_planeY.size()) &&
         readPlane(m_planeU, m_planeU.size()) &&
         readPlane(m_planeV, m_planeV.size());
}

std::array<CPelBuf, MAX_NUM_COMPONENT> YuvFrameReader::planeViews() const
{
  const Int cw = m_width / 2;
  const Int ch = m_height / 2;
  return {
    CPelBuf(m_planeY.data(), m_width, m_width, m_height),
    CPelBuf(m_planeU.data(), cw, cw, ch),
    CPelBuf(m_planeV.data(), cw, cw, ch),
  };
}

bool YuvFrameWriter::open(const std::string& path, Int width, Int height)
{
  m_file.close();
  if (!isValidYuvDimensions(width, height))
  {
    return false;
  }
  m_file.open(path, std::ios::binary | std::ios::trunc);
  if (!m_file)
  {
    return false;
  }
  m_width  = width;
  m_height = height;
  m_byteScratch.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
  return true;
}

bool YuvFrameWriter::writeFrame(const Picture& pic)
{
  for (Int c = 0; c < MAX_NUM_COMPONENT; ++c)
  {
    const ComponentID comp   = ComponentID(c);
    const CPelBuf     buf    = pic.recBuf(comp);
    const Int         outW   = (c == COMPONENT_Y) ? m_width : (m_width / 2);
    const Int         outH   = (c == COMPONENT_Y) ? m_height : (m_height / 2);
    assert(outW <= buf.width && outH <= buf.height);

    size_t idx = 0;
    for (Int y = 0; y < outH; ++y)
    {
      const Pel* row = buf.row(static_cast<uint32_t>(y));
      for (Int x = 0; x < outW; ++x)
      {
        m_byteScratch[idx++] = static_cast<uint8_t>(std::clamp(static_cast<Int>(row[x]), 0, 255));
      }
    }
    m_file.write(reinterpret_cast<const char*>(m_byteScratch.data()), static_cast<std::streamsize>(idx));
    if (!m_file)
    {
      return false;
    }
  }
  m_file.flush();
  return static_cast<bool>(m_file);
}
