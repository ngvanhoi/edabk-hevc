#pragma once

#include "CommonLib/BitStream.h"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

inline void replayCabac(OutputBitstream& substream)
{
  if (!std::getenv("EDABK_CABAC_REPLAY")) return;
  static unsigned frame = 0;
  std::ifstream input("rtl." + std::to_string(frame++) + ".rbsp", std::ios::binary);
  if (!input) throw std::runtime_error("Missing CABAC RTL output");
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
  if (bytes.empty()) throw std::runtime_error("Empty CABAC RTL output");
  substream.clear();
  substream.appendBytes(bytes.data(), bytes.size());
}
