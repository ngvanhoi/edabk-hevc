/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "YuvIO.h"

#include <algorithm>
#include <cassert>

bool YuvFrameReader::open(const std::string& path, Int width, Int height, Int frameSkip)
{
  m_file.close();
  m_file.open(path, std::ios::binary);
  if (!m_file)
  {
    return false;
  }

  m_width  = width;
  m_height = height;

  const size_t ySize  = static_cast<size_t>(width) * static_cast<size_t>(height);
  const size_t uvSize = static_cast<size_t>(width / 2) * static_cast<size_t>(height / 2);
  m_byteScratch.resize(ySize);
  m_planeY.resize(ySize);
  m_planeU.resize(uvSize);
  m_planeV.resize(uvSize);

  if (frameSkip > 0)
  {
    const std::streamoff frameBytes = static_cast<std::streamoff>(ySize + 2 * uvSize);
    m_file.seekg(static_cast<std::streamoff>(frameSkip) * frameBytes, std::ios::beg);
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
