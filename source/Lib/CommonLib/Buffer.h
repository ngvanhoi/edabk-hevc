/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_BUFFER_H
#define EDABK_HEVC_COMMONLIB_BUFFER_H

#include "Area.h"
#include "CommonDef.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <type_traits>
#include <vector>

template <typename T>
struct AreaBuf : public Size
{
  T*        buf    = nullptr;
  ptrdiff_t stride = 0;

  AreaBuf() = default;
  AreaBuf(T* data, ptrdiff_t rowStride, uint32_t w, uint32_t h)
    : Size(w, h), buf(data), stride(rowStride)
  {
  }
  AreaBuf(T* data, ptrdiff_t rowStride, Size s)
    : Size(s), buf(data), stride(rowStride)
  {
  }

  operator AreaBuf<const T>() const
  {
    return AreaBuf<const T>(buf, stride, width, height);
  }

  T& at(uint32_t x, uint32_t y)
  {
    assert(buf != nullptr && x < width && y < height);
    return buf[static_cast<ptrdiff_t>(y) * stride + static_cast<ptrdiff_t>(x)];
  }

  const T& at(uint32_t x, uint32_t y) const
  {
    assert(buf != nullptr && x < width && y < height);
    return buf[static_cast<ptrdiff_t>(y) * stride + static_cast<ptrdiff_t>(x)];
  }

  T* row(uint32_t y)
  {
    assert(buf != nullptr && y < height);
    return buf + static_cast<ptrdiff_t>(y) * stride;
  }

  const T* row(uint32_t y) const
  {
    assert(buf != nullptr && y < height);
    return buf + static_cast<ptrdiff_t>(y) * stride;
  }

  AreaBuf<T> subBuf(uint32_t subX, uint32_t subY, uint32_t subW, uint32_t subH) const
  {
    assert(subX + subW <= width && subY + subH <= height);
    return AreaBuf<T>(buf + static_cast<ptrdiff_t>(subY) * stride + static_cast<ptrdiff_t>(subX),
                      stride, subW, subH);
  }

  AreaBuf<T> subBuf(const Area& localArea) const
  {
    assert(localArea.x >= 0 && localArea.y >= 0);
    return subBuf(static_cast<uint32_t>(localArea.x),
                  static_cast<uint32_t>(localArea.y),
                  localArea.width,
                  localArea.height);
  }

  void copyFrom(AreaBuf<const std::remove_const_t<T>> src)
  {
    assert(width == src.width && height == src.height);
    for (uint32_t y = 0; y < height; ++y)
    {
      T*       dstRow = row(y);
      const T* srcRow = src.row(y);
      for (uint32_t x = 0; x < width; ++x)
      {
        dstRow[x] = srcRow[x];
      }
    }
  }
};

using PelBuf    = AreaBuf<Pel>;
using CPelBuf   = AreaBuf<const Pel>;
using CoeffBuf  = AreaBuf<TCoeff>;
using CCoeffBuf = AreaBuf<const TCoeff>;

class PelStorage
{
public:
  void create(uint32_t lumaWidth, uint32_t lumaHeight)
  {
    assert((lumaWidth & 1u) == 0 && (lumaHeight & 1u) == 0);
    m_sizes[COMPONENT_Y]  = Size(lumaWidth, lumaHeight);
    m_sizes[COMPONENT_Cb] = Size(lumaWidth >> 1, lumaHeight >> 1);
    m_sizes[COMPONENT_Cr] = Size(lumaWidth >> 1, lumaHeight >> 1);
    for (uint32_t comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
    {
      m_data[comp].assign(m_sizes[comp].area(), Pel(0));
    }
  }

  void clear()
  {
    for (uint32_t comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
    {
      std::fill(m_data[comp].begin(), m_data[comp].end(), Pel(0));
    }
  }

  PelBuf planeBuf(ComponentID comp)
  {
    return PelBuf(m_data[comp].data(), static_cast<ptrdiff_t>(m_sizes[comp].width), m_sizes[comp]);
  }

  CPelBuf planeBuf(ComponentID comp) const
  {
    return CPelBuf(m_data[comp].data(), static_cast<ptrdiff_t>(m_sizes[comp].width), m_sizes[comp]);
  }

  PelBuf subPlaneBuf(ComponentID comp, const Area& lumaArea)
  {
    return planeBuf(comp).subBuf(lumaToComponent420(lumaArea, comp));
  }

  CPelBuf subPlaneBuf(ComponentID comp, const Area& lumaArea) const
  {
    return planeBuf(comp).subBuf(lumaToComponent420(lumaArea, comp));
  }

  Size lumaSize() const { return m_sizes[COMPONENT_Y]; }

private:
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT> m_data;
  std::array<Size, MAX_NUM_COMPONENT>             m_sizes;
};

#endif // EDABK_HEVC_COMMONLIB_BUFFER_H
