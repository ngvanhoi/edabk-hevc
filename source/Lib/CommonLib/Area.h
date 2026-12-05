/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_AREA_H
#define EDABK_HEVC_COMMONLIB_AREA_H

#include "CommonDef.h"

#include <algorithm>
#include <cassert>
#include <cstdint>

struct Position
{
  int32_t x = 0;
  int32_t y = 0;

  constexpr Position() = default;
  constexpr Position(int32_t px, int32_t py) : x(px), y(py) {}

  constexpr bool operator==(const Position& other) const { return x == other.x && y == other.y; }
  constexpr bool operator!=(const Position& other) const { return !(*this == other); }
};

struct Size
{
  uint32_t width  = 0;
  uint32_t height = 0;

  constexpr Size() = default;
  constexpr Size(uint32_t w, uint32_t h) : width(w), height(h) {}

  constexpr uint32_t area() const { return width * height; }
  constexpr bool     empty() const { return width == 0 || height == 0; }
  constexpr bool     operator==(const Size& other) const { return width == other.width && height == other.height; }
  constexpr bool     operator!=(const Size& other) const { return !(*this == other); }
};

struct Area : public Position, public Size
{
  constexpr Area() = default;
  constexpr Area(int32_t px, int32_t py, uint32_t w, uint32_t h) : Position(px, py), Size(w, h) {}
  constexpr Area(Position p, Size s) : Position(p), Size(s) {}

  constexpr Position pos() const { return Position(x, y); }
  constexpr Size     size() const { return Size(width, height); }

  constexpr bool contains(Position p) const
  {
    return p.x >= x && p.x < x + static_cast<int32_t>(width) &&
           p.y >= y && p.y < y + static_cast<int32_t>(height);
  }

  constexpr bool contains(const Area& other) const
  {
    return other.x >= x &&
           other.y >= y &&
           (other.x + static_cast<int32_t>(other.width)) <= (x + static_cast<int32_t>(width)) &&
           (other.y + static_cast<int32_t>(other.height)) <= (y + static_cast<int32_t>(height));
  }

  Area clipTo(uint32_t maxW, uint32_t maxH) const
  {
    const int32_t x0 = std::max<int32_t>(0, x);
    const int32_t y0 = std::max<int32_t>(0, y);
    const int32_t x1 = std::min<int32_t>(static_cast<int32_t>(maxW), x + static_cast<int32_t>(width));
    const int32_t y1 = std::min<int32_t>(static_cast<int32_t>(maxH), y + static_cast<int32_t>(height));
    if (x1 <= x0 || y1 <= y0)
    {
      return Area();
    }
    return Area(x0, y0, static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0));
  }

  constexpr bool operator==(const Area& other) const
  {
    return Position::operator==(other) && Size::operator==(other);
  }
  constexpr bool operator!=(const Area& other) const { return !(*this == other); }
};

inline constexpr Position lumaToChroma420(Position lumaPos)
{
  return Position(lumaPos.x >> 1, lumaPos.y >> 1);
}

inline constexpr Size lumaToChroma420(Size lumaSize)
{
  return Size(lumaSize.width >> 1, lumaSize.height >> 1);
}

inline constexpr Area lumaToChroma420(const Area& lumaArea)
{
  return Area(lumaArea.x >> 1, lumaArea.y >> 1, lumaArea.width >> 1, lumaArea.height >> 1);
}

inline constexpr Area lumaToComponent420(const Area& lumaArea, ComponentID comp)
{
  return (comp == COMPONENT_Y) ? lumaArea : lumaToChroma420(lumaArea);
}

inline constexpr uint32_t zOrderInCtu4x4(uint32_t localLumaX, uint32_t localLumaY)
{
  const uint32_t ux = (localLumaX >> 2) & 0xFu;
  const uint32_t uy = (localLumaY >> 2) & 0xFu;
  uint32_t       z  = 0;
  for (uint32_t b = 0; b < 4; ++b)
  {
    z |= ((ux >> b) & 1u) << (2u * b);
    z |= ((uy >> b) & 1u) << (2u * b + 1u);
  }
  return z;
}

#endif // EDABK_HEVC_COMMONLIB_AREA_H
