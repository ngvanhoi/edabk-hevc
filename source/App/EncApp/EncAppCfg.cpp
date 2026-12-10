/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncAppCfg.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
std::string trim(const std::string& s)
{
  size_t start = 0;
  while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
  {
    ++start;
  }
  size_t end = s.size();
  while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
  {
    --end;
  }
  return s.substr(start, end - start);
}

std::string toLower(std::string s)
{
  for (char& ch : s)
  {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return s;
}

bool parseBoolValue(const std::string& val, bool& out)
{
  const std::string low = toLower(trim(val));
  if (low == "1" || low == "true" || low == "yes" || low == "on")
  {
    out = true;
    return true;
  }
  if (low == "0" || low == "false" || low == "no" || low == "off")
  {
    out = false;
    return true;
  }
  return false;
}

bool parseIntValue(const std::string& val, Int& out)
{
  const std::string t = trim(val);
  if (t.empty())
  {
    return false;
  }
  errno        = 0;
  char* endPtr = nullptr;
  long  parsed = std::strtol(t.c_str(), &endPtr, 10);
  if (errno == ERANGE || endPtr == t.c_str() || *endPtr != '\0' || parsed < INT_MIN || parsed > INT_MAX)
  {
    return false;
  }
  out = static_cast<Int>(parsed);
  return true;
}

bool parseDoubleValue(const std::string& val, Double& out)
{
  const std::string t = trim(val);
  if (t.empty())
  {
    return false;
  }
  errno         = 0;
  char*  endPtr = nullptr;
  double parsed = std::strtod(t.c_str(), &endPtr);
  if (errno == ERANGE || endPtr == t.c_str() || *endPtr != '\0' || !std::isfinite(parsed))
  {
    return false;
  }
  out = parsed;
  return true;
}

bool applyKeyValue(const std::string& keyRaw, const std::string& valRaw, EncAppOptions& opts, std::string& errMsg)
{
  errMsg.clear();
  const std::string key = toLower(trim(keyRaw));
  const std::string val = trim(valRaw);

  if (key == "inputfile")
  {
    opts.inputFile = val;
  }
  else if (key == "bitstreamfile")
  {
    opts.bitstreamFile = val;
  }
  else if (key == "reconfile")
  {
    opts.reconFile = val;
  }
  else if (key == "profile")
  {
    opts.enc.profile = toLower(val);
  }
  else if (key == "level")
  {
    opts.enc.level = toLower(val);
  }
  else if (key == "sourcewidth")
  {
    return parseIntValue(val, opts.inputWidth);
  }
  else if (key == "sourceheight")
  {
    return parseIntValue(val, opts.inputHeight);
  }
  else if (key == "framerate")
  {
    return parseIntValue(val, opts.enc.frameRate);
  }
  else if (key == "frameskip")
  {
    return parseIntValue(val, opts.frameSkip);
  }
  else if (key == "framestobeencoded")
  {
    return parseIntValue(val, opts.enc.framesToBeEncoded);
  }
  else if (key == "qp")
  {
    return parseIntValue(val, opts.enc.qp);
  }
  else if (key == "intraperiod")
  {
    return parseIntValue(val, opts.enc.intraPeriod);
  }
  else if (key == "decodingrefreshtype")
  {
    return parseIntValue(val, opts.enc.decodingRefreshType);
  }
  else if (key == "gopsize")
  {
    return parseIntValue(val, opts.enc.gopSize);
  }
  else if (key == "rewriteparamsetsflag")
  {
    return parseBoolValue(val, opts.enc.reWriteParamSetsFlag);
  }
  else if (key == "maxcuwidth")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.maxCUWidth = static_cast<UInt>(v);
  }
  else if (key == "maxcuheight")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.maxCUHeight = static_cast<UInt>(v);
  }
  else if (key == "maxpartitiondepth")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.maxPartitionDepth = static_cast<UInt>(v);
  }
  else if (key == "quadtreetulog2maxsize")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.quadtreeTULog2MaxSize = static_cast<UInt>(v);
  }
  else if (key == "quadtreetulog2minsize")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.quadtreeTULog2MinSize = static_cast<UInt>(v);
  }
  else if (key == "quadtreetumaxdepthintra")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.quadtreeTUMaxDepthIntra = static_cast<UInt>(v);
  }
  else if (key == "quadtreetumaxdepthinter")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.quadtreeTUMaxDepthInter = static_cast<UInt>(v);
  }
  else if (key == "amp")
  {
    return parseBoolValue(val, opts.enc.useAMP);
  }
  else if (key == "sao")
  {
    return parseBoolValue(val, opts.enc.useSAO);
  }
  else if (key == "saolcuboundary")
  {
    return parseBoolValue(val, opts.enc.saoLcuBoundary);
  }
  else if (key == "testsaodisableatpicturelevel")
  {
    return parseBoolValue(val, opts.enc.testSAODisableAtPictureLevel);
  }
  else if (key == "saoencodingrate")
  {
    return parseDoubleValue(val, opts.enc.saoEncodingRate);
  }
  else if (key == "saoencodingratechroma")
  {
    return parseDoubleValue(val, opts.enc.saoEncodingRateChroma);
  }
  else if (key == "rdoq")
  {
    return parseBoolValue(val, opts.enc.useRDOQ);
  }
  else if (key == "rdoqts")
  {
    return parseBoolValue(val, opts.enc.useRDOQTS);
  }
  else if (key == "transformskip")
  {
    return parseBoolValue(val, opts.enc.useTransformSkip);
  }
  else if (key == "transformskipfast")
  {
    return parseBoolValue(val, opts.enc.useTransformSkipFast);
  }
  else if (key == "transformskiplog2maxsize")
  {
    Int v = 0;
    if (!parseIntValue(val, v) || v < 0) return false;
    opts.enc.log2MaxTransformSkipBlockSize = static_cast<UInt>(v);
  }
  else if (key == "signhideflag")
  {
    return parseBoolValue(val, opts.enc.useSignDataHiding);
  }
  else if (key == "strongintrasmoothing")
  {
    return parseBoolValue(val, opts.enc.useStrongIntraSmoothing);
  }
  else if (key == "fastudiusempmenabled")
  {
    return parseBoolValue(val, opts.enc.fastUDIUseMPM);
  }
  else if (key == "tmvpmode")
  {
    return parseIntValue(val, opts.enc.tmvpModeId);
  }
  else if (key == "loopfilterdisable")
  {
    return parseBoolValue(val, opts.enc.loopFilterDisable);
  }
  else if (key == "loopfilteroffsetinpps")
  {
    return parseBoolValue(val, opts.enc.loopFilterOffsetInPPS);
  }
  else if (key == "loopfilterbetaoffset_div2")
  {
    return parseIntValue(val, opts.enc.loopFilterBetaOffsetDiv2);
  }
  else if (key == "loopfiltertcoffset_div2")
  {
    return parseIntValue(val, opts.enc.loopFilterTcOffsetDiv2);
  }
  else if (key == "lfcrosssliceboundaryflag")
  {
    return parseBoolValue(val, opts.enc.lfCrossSliceBoundaryFlag);
  }
  else if (key == "lfcrosstileboundaryflag")
  {
    return parseBoolValue(val, opts.enc.lfCrossTileBoundaryFlag);
  }
  else if (key == "internalbitdepth")
  {
    return parseIntValue(val, opts.enc.internalBitDepth);
  }
  else if (key == "inputbitdepth")
  {
    return parseIntValue(val, opts.inputBitDepth);
  }
  else if (key == "inputchromaformat")
  {
    return parseIntValue(val, opts.inputChromaFormat);
  }
  else if (key == "chromaformatidc")
  {
    return parseIntValue(val, opts.chromaFormatIDC);
  }
  else if (key == "conformancewindowmode")
  {
    return parseIntValue(val, opts.conformanceWindowMode);
  }
  else if (key == "cabaczerowordpadding")
  {
    return parseBoolValue(val, opts.enc.cabacZeroWordPaddingEnabled);
  }
  else if (key == "mode")
  {
    const std::string low = toLower(val);
    if (low == "exact")
    {
      opts.enc.mode = EncMode::Exact;
    }
    else if (low == "turbo")
    {
      opts.enc.mode = EncMode::Turbo;
    }
    else
    {
      errMsg = "Invalid Mode '" + val + "' (expected 'exact' or 'turbo')";
      return false;
    }
  }
  else if (key == "fastsearch" || key == "searchrange" || key == "hadamardme"
           || key == "fen" || key == "fdm" || key == "lastvalidframe")
  {
    // Harmless Inter-only / sequence-metadata keys ignored in All-Intra mode.
  }
  else if (key == "maxdeltaqp" || key == "maxcudqpdepth" || key == "deltaqprd"
           || key == "deblockingfiltermetric" || key == "slicemode"
           || key == "numtilecolumnsminus1" || key == "numtilerowsminus1"
           || key == "wavefrontsynchro" || key == "scalinglist")
  {
    Int v = 0;
    if (!parseIntValue(val, v)) return false;
    if (v != 0)
    {
      errMsg = "Unsupported out-of-scope option '" + keyRaw + "' (must be 0)";
      return false;
    }
  }
  else if (key == "pcmenabledflag" || key == "tileuniformspacing"
           || key == "transquantbypassenable" || key == "cutransquantbypassflagforce")
  {
    bool v = false;
    if (!parseBoolValue(val, v)) return false;
    if (v)
    {
      errMsg = "Unsupported out-of-scope option '" + keyRaw + "' (must be disabled)";
      return false;
    }
  }
  else if (key == "sliceargument" || key == "pcmlog2maxsize" || key == "pcmlog2minsize"
           || key == "pcminputbitdepthflag" || key == "pcmfilterdisableflag"
           || key == "tilecolumnwidtharray" || key == "tilerowheightarray"
           || key == "scalinglistfile")
  {
    // Companion keys for disabled out-of-scope features (enforced to 0 above).
  }
  else
  {
    errMsg = "Unsupported or unknown config key: '" + keyRaw + "'";
    return false;
  }
  return true;
}

bool parseConfigFile(const std::string& path, EncAppOptions& opts, std::string& errMsg)
{
  std::ifstream in(path);
  if (!in)
  {
    errMsg = "Cannot open config file: " + path;
    return false;
  }

  std::string line;
  Int         lineNum = 0;
  while (std::getline(in, line))
  {
    ++lineNum;
    const size_t hashPos = line.find('#');
    if (hashPos != std::string::npos)
    {
      line.erase(hashPos);
    }
    const std::string cleaned = trim(line);
    if (cleaned.empty())
    {
      continue;
    }

    size_t sepPos = cleaned.find(':');
    if (sepPos == std::string::npos)
    {
      sepPos = cleaned.find('=');
    }
    if (sepPos == std::string::npos)
    {
      errMsg = "Malformed config line (expected ':' or '=') at " + path + ":" + std::to_string(lineNum);
      return false;
    }

    const std::string key = trim(cleaned.substr(0, sepPos));
    const std::string val = trim(cleaned.substr(sepPos + 1));
    std::string       keyErr;
    if (!applyKeyValue(key, val, opts, keyErr))
    {
      std::ostringstream oss;
      if (!keyErr.empty())
      {
        oss << keyErr << " at " << path << ":" << lineNum;
      }
      else
      {
        oss << "Invalid value for '" << key << "' at " << path << ":" << lineNum << " ('" << val << "')";
      }
      errMsg = oss.str();
      return false;
    }
  }
  return true;
}

bool validateAndFinalize(EncAppOptions& opts, std::string& errMsg)
{
  if (opts.inputFile.empty())
  {
    errMsg = "Missing -i / InputFile";
    return false;
  }
  if (opts.inputWidth <= 0 || opts.inputHeight <= 0)
  {
    errMsg = "Missing or invalid SourceWidth/SourceHeight";
    return false;
  }
  if (opts.frameSkip < 0)
  {
    errMsg = "FrameSkip must be >= 0";
    return false;
  }
  if (opts.conformanceWindowMode != 0 && opts.conformanceWindowMode != 1)
  {
    errMsg = "EncApp currently supports ConformanceWindowMode 0 or 1 only";
    return false;
  }
  if (opts.inputBitDepth != 8)
  {
    errMsg = "EncApp currently supports 8-bit 4:2:0 only";
    return false;
  }
  if (opts.inputChromaFormat != 420 || opts.chromaFormatIDC != 420)
  {
    errMsg = "EncApp currently supports 4:2:0 chroma format only";
    return false;
  }
  if ((opts.inputWidth & 1) != 0 || (opts.inputHeight & 1) != 0)
  {
    errMsg = "SourceWidth and SourceHeight must be even for 4:2:0 chroma format";
    return false;
  }

  opts.enc.sourceWidth   = opts.inputWidth;
  opts.enc.sourceHeight  = opts.inputHeight;
  opts.enc.confWinLeft   = 0;
  opts.enc.confWinRight  = 0;
  opts.enc.confWinTop    = 0;
  opts.enc.confWinBottom = 0;

  if (opts.conformanceWindowMode == 1 && opts.enc.maxCUHeight == 64u
      && opts.enc.maxPartitionDepth >= 1u && opts.enc.maxPartitionDepth <= 4u)
  {
    const Int minCuSize = static_cast<Int>(opts.enc.maxCUHeight >> (opts.enc.maxPartitionDepth - 1u));
    const Int minMult   = std::max(8, minCuSize);
    if (opts.enc.sourceWidth % minMult != 0)
    {
      opts.enc.confWinRight = ((opts.enc.sourceWidth / minMult) + 1) * minMult - opts.enc.sourceWidth;
      opts.enc.sourceWidth += opts.enc.confWinRight;
    }
    if (opts.enc.sourceHeight % minMult != 0)
    {
      opts.enc.confWinBottom = ((opts.enc.sourceHeight / minMult) + 1) * minMult - opts.enc.sourceHeight;
      opts.enc.sourceHeight += opts.enc.confWinBottom;
    }
  }
  return validateEncCfg(opts.enc, errMsg);
}
} // namespace

bool parseEncAppArgs(int argc, const char* const* argv, EncAppOptions& opts, std::string& errMsg)
{
  auto needValue = [&](int& i, const std::string& flag) -> const char* {
    if (i + 1 >= argc)
    {
      errMsg = "Missing argument value after " + flag;
      return nullptr;
    }
    return argv[++i];
  };
  auto applyShortOpt = [&](const char* key, const std::string& flag, int& i) -> bool {
    const char* v = needValue(i, flag);
    if (!v) return false;
    if (!applyKeyValue(key, v, opts, errMsg))
    {
      if (errMsg.empty()) errMsg = "Invalid value for option " + flag + " ('" + std::string(v) + "')";
      return false;
    }
    return true;
  };

  for (int i = 1; i < argc; ++i)
  {
    const std::string arg = argv[i];
    if (arg == "-h" || arg == "--help")
    {
      opts.helpRequested = true;
      return true;
    }
    if (arg == "-c")
    {
      const char* cfgPath = needValue(i, arg);
      if (!cfgPath || !parseConfigFile(cfgPath, opts, errMsg))
      {
        return false;
      }
    }
    else if (arg == "-i")
    {
      const char* v = needValue(i, arg);
      if (!v) return false;
      opts.inputFile = v;
    }
    else if (arg == "-b")
    {
      const char* v = needValue(i, arg);
      if (!v) return false;
      opts.bitstreamFile = v;
    }
    else if (arg == "-o")
    {
      const char* v = needValue(i, arg);
      if (!v) return false;
      opts.reconFile = v;
    }
    else if (arg == "-wdt")
    {
      if (!applyShortOpt("SourceWidth", arg, i)) return false;
    }
    else if (arg == "-hgt")
    {
      if (!applyShortOpt("SourceHeight", arg, i)) return false;
    }
    else if (arg == "-fr")
    {
      if (!applyShortOpt("FrameRate", arg, i)) return false;
    }
    else if (arg == "-fs")
    {
      if (!applyShortOpt("FrameSkip", arg, i)) return false;
    }
    else if (arg == "-f")
    {
      if (!applyShortOpt("FramesToBeEncoded", arg, i)) return false;
    }
    else if (arg == "-q")
    {
      if (!applyShortOpt("QP", arg, i)) return false;
    }
    else if (arg == "-ip")
    {
      if (!applyShortOpt("IntraPeriod", arg, i)) return false;
    }
    else if (arg == "-dr")
    {
      if (!applyShortOpt("DecodingRefreshType", arg, i)) return false;
    }
    else if (arg == "-g")
    {
      if (!applyShortOpt("GOPSize", arg, i)) return false;
    }
    else if (arg.size() > 2 && arg[0] == '-' && arg[1] == '-')
    {
      const std::string body = arg.substr(2);
      const size_t      eq   = body.find('=');
      if (eq != std::string::npos)
      {
        const std::string k = body.substr(0, eq);
        const std::string v = body.substr(eq + 1);
        if (!applyKeyValue(k, v, opts, errMsg))
        {
          if (errMsg.empty()) errMsg = "Invalid value for option --" + k;
          return false;
        }
      }
      else
      {
        const char* v = needValue(i, arg);
        if (!v || !applyKeyValue(body, v, opts, errMsg))
        {
          if (errMsg.empty()) errMsg = "Invalid value for option --" + body;
          return false;
        }
      }
    }
    else
    {
      errMsg = "Unknown argument: " + arg;
      return false;
    }
  }

  return validateAndFinalize(opts, errMsg);
}
