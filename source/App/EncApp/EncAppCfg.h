/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCAPP_ENCAPPCFG_H
#define EDABK_HEVC_ENCAPP_ENCAPPCFG_H

#include "EncoderLib/EncLib.h"

#include <string>
#include <vector>

struct EncAppOptions
{
  EncCfg                   enc;
  std::string              inputFile;
  std::string              bitstreamFile = "str.bin";
  std::string              reconFile;
  std::vector<std::string> configFiles;
  Int         inputWidth             = 0;
  Int         inputHeight            = 0;
  Int         inputBitDepth          = 8;
  Int         inputChromaFormat      = 420;
  Int         chromaFormatIDC        = 420;
  Int         frameSkip              = 0;
  Int         conformanceWindowMode  = 0;
  bool        helpRequested          = false;
};

bool parseEncAppArgs(int argc, const char* const* argv, EncAppOptions& opts, std::string& errMsg);

#endif
