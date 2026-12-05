/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCAPP_YUVIO_H
#define EDABK_HEVC_ENCAPP_YUVIO_H

#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/Picture.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

class YuvFrameReader
{
public:
  bool open(const std::string& path, Int width, Int height, Int frameSkip = 0);
  bool readNextFrame();

  std::array<CPelBuf, MAX_NUM_COMPONENT> planeViews() const;

private:
  std::ifstream        m_file;
  Int                  m_width  = 0;
  Int                  m_height = 0;
  std::vector<uint8_t> m_byteScratch;
  std::vector<Pel>     m_planeY;
  std::vector<Pel>     m_planeU;
  std::vector<Pel>     m_planeV;
};

class YuvFrameWriter
{
public:
  bool open(const std::string& path, Int width, Int height);
  bool writeFrame(const Picture& pic);

private:
  std::ofstream        m_file;
  Int                  m_width  = 0;
  Int                  m_height = 0;
  std::vector<uint8_t> m_byteScratch;
};

#endif
