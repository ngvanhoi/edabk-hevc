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
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <system_error>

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

bool parseUIntList(const std::string& val, std::vector<UInt>& out)
{
  out.clear();
  const std::string t = trim(val);
  if (t.empty())
  {
    return true;
  }
  std::string normalized = t;
  std::replace(normalized.begin(), normalized.end(), ',', ' ');
  std::istringstream iss(normalized);
  std::string        tok;
  while (iss >> tok)
  {
    Int v = 0;
    if (!parseIntValue(tok, v) || v <= 0)
    {
      return false;
    }
    out.push_back(static_cast<UInt>(v));
  }
  return !out.empty();
}

template <std::string EncAppOptions::* Member>
bool setAppString(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  opts.*Member = val;
  return true;
}

template <Int EncAppOptions::* Member>
bool setAppInt(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  return parseIntValue(val, opts.*Member);
}

template <std::string EncCfg::* Member>
bool setEncLowerString(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  opts.enc.*Member = toLower(val);
  return true;
}

template <Int EncCfg::* Member>
bool setEncInt(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  return parseIntValue(val, opts.enc.*Member);
}

template <UInt EncCfg::* Member>
bool setEncNonNegUInt(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  Int v = 0;
  if (!parseIntValue(val, v) || v < 0)
  {
    return false;
  }
  opts.enc.*Member = static_cast<UInt>(v);
  return true;
}

template <bool EncCfg::* Member>
bool setEncBool(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  return parseBoolValue(val, opts.enc.*Member);
}

template <Double EncCfg::* Member>
bool setEncDouble(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  return parseDoubleValue(val, opts.enc.*Member);
}

template <std::vector<UInt> EncCfg::* Member>
bool setEncUIntList(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& /*errMsg*/)
{
  return parseUIntList(val, opts.enc.*Member);
}

bool setEncMode(EncAppOptions& opts, const std::string& /*keyRaw*/, const std::string& val, std::string& errMsg)
{
  const std::string low = toLower(val);
  if (low == "exact")
  {
    opts.enc.mode = EncMode::Exact;
    return true;
  }
  if (low == "fast")
  {
    opts.enc.mode = EncMode::Fast;
    return true;
  }
  errMsg = "Invalid Mode '" + val + "' (expected 'exact' or 'fast')";
  return false;
}

bool ignoreOption(EncAppOptions& /*opts*/, const std::string& /*keyRaw*/, const std::string& /*val*/, std::string& /*errMsg*/)
{
  return true;
}

bool rejectNonZeroInt(EncAppOptions& /*opts*/, const std::string& keyRaw, const std::string& val, std::string& errMsg)
{
  Int v = 0;
  if (!parseIntValue(val, v))
  {
    return false;
  }
  if (v != 0)
  {
    errMsg = "Unsupported out-of-scope option '" + keyRaw + "' (must be 0)";
    return false;
  }
  return true;
}

bool rejectTrueBool(EncAppOptions& /*opts*/, const std::string& keyRaw, const std::string& val, std::string& errMsg)
{
  bool v = false;
  if (!parseBoolValue(val, v))
  {
    return false;
  }
  if (v)
  {
    errMsg = "Unsupported out-of-scope option '" + keyRaw + "' (must be disabled)";
    return false;
  }
  return true;
}

using OptionSetter = bool (*)(EncAppOptions& opts, const std::string& keyRaw, const std::string& val, std::string& errMsg);

struct OptionDescriptor
{
  const char*  key;
  const char*  shortFlag;
  bool         rawCliVal;
  OptionSetter apply;
};

constexpr OptionDescriptor kOptionTable[] = {
  // File I/O & App options
  { "inputfile", "-i", true, &setAppString<&EncAppOptions::inputFile> },
  { "bitstreamfile", "-b", true, &setAppString<&EncAppOptions::bitstreamFile> },
  { "reconfile", "-o", true, &setAppString<&EncAppOptions::reconFile> },
  { "profile", nullptr, false, &setEncLowerString<&EncCfg::profile> },
  { "level", nullptr, false, &setEncLowerString<&EncCfg::level> },
  { "sourcewidth", "-wdt", false, &setAppInt<&EncAppOptions::inputWidth> },
  { "sourceheight", "-hgt", false, &setAppInt<&EncAppOptions::inputHeight> },
  { "framerate", "-fr", false, &setEncInt<&EncCfg::frameRate> },
  { "frameskip", "-fs", false, &setAppInt<&EncAppOptions::frameSkip> },
  { "framestobeencoded", "-f", false, &setEncInt<&EncCfg::framesToBeEncoded> },
  { "qp", "-q", false, &setEncInt<&EncCfg::qp> },
  { "intraperiod", "-ip", false, &setEncInt<&EncCfg::intraPeriod> },
  { "decodingrefreshtype", "-dr", false, &setEncInt<&EncCfg::decodingRefreshType> },
  { "gopsize", "-g", false, &setEncInt<&EncCfg::gopSize> },
  { "rewriteparamsetsflag", nullptr, false, &setEncBool<&EncCfg::reWriteParamSetsFlag> },

  // CU / TU structure
  { "maxcuwidth", nullptr, false, &setEncNonNegUInt<&EncCfg::maxCUWidth> },
  { "maxcuheight", nullptr, false, &setEncNonNegUInt<&EncCfg::maxCUHeight> },
  { "maxpartitiondepth", nullptr, false, &setEncNonNegUInt<&EncCfg::maxPartitionDepth> },
  { "quadtreetulog2maxsize", nullptr, false, &setEncNonNegUInt<&EncCfg::quadtreeTULog2MaxSize> },
  { "quadtreetulog2minsize", nullptr, false, &setEncNonNegUInt<&EncCfg::quadtreeTULog2MinSize> },
  { "quadtreetumaxdepthintra", nullptr, false, &setEncNonNegUInt<&EncCfg::quadtreeTUMaxDepthIntra> },
  { "quadtreetumaxdepthinter", nullptr, false, &setEncNonNegUInt<&EncCfg::quadtreeTUMaxDepthInter> },
  { "amp", nullptr, false, &setEncBool<&EncCfg::useAMP> },

  // SAO
  { "sao", nullptr, false, &setEncBool<&EncCfg::useSAO> },
  { "saolcuboundary", nullptr, false, &setEncBool<&EncCfg::saoLcuBoundary> },
  { "testsaodisableatpicturelevel", nullptr, false, &setEncBool<&EncCfg::testSAODisableAtPictureLevel> },
  { "saoencodingrate", nullptr, false, &setEncDouble<&EncCfg::saoEncodingRate> },
  { "saoencodingratechroma", nullptr, false, &setEncDouble<&EncCfg::saoEncodingRateChroma> },

  // Quant / TransformSkip / Intra
  { "rdoq", nullptr, false, &setEncBool<&EncCfg::useRDOQ> },
  { "rdoqts", nullptr, false, &setEncBool<&EncCfg::useRDOQTS> },
  { "transformskip", nullptr, false, &setEncBool<&EncCfg::useTransformSkip> },
  { "transformskipfast", nullptr, false, &setEncBool<&EncCfg::useTransformSkipFast> },
  { "transformskiplog2maxsize", nullptr, false, &setEncNonNegUInt<&EncCfg::log2MaxTransformSkipBlockSize> },
  { "signhideflag", nullptr, false, &setEncBool<&EncCfg::useSignDataHiding> },
  { "strongintrasmoothing", nullptr, false, &setEncBool<&EncCfg::useStrongIntraSmoothing> },
  { "fastudiusempmenabled", nullptr, false, &setEncBool<&EncCfg::fastUDIUseMPM> },
  { "tmvpmode", nullptr, false, &setEncInt<&EncCfg::tmvpModeId> },

  // Deblocking
  { "loopfilterdisable", nullptr, false, &setEncBool<&EncCfg::loopFilterDisable> },
  { "loopfilteroffsetinpps", nullptr, false, &setEncBool<&EncCfg::loopFilterOffsetInPPS> },
  { "loopfilterbetaoffset_div2", nullptr, false, &setEncInt<&EncCfg::loopFilterBetaOffsetDiv2> },
  { "loopfiltertcoffset_div2", nullptr, false, &setEncInt<&EncCfg::loopFilterTcOffsetDiv2> },
  { "lfcrosssliceboundaryflag", nullptr, false, &setEncBool<&EncCfg::lfCrossSliceBoundaryFlag> },
  { "lfcrosstileboundaryflag", nullptr, false, &setEncBool<&EncCfg::lfCrossTileBoundaryFlag> },

  // Bit depth / Chroma / Window / Mode
  { "internalbitdepth", nullptr, false, &setEncInt<&EncCfg::internalBitDepth> },
  { "inputbitdepth", nullptr, false, &setAppInt<&EncAppOptions::inputBitDepth> },
  { "inputchromaformat", nullptr, false, &setAppInt<&EncAppOptions::inputChromaFormat> },
  { "chromaformatidc", nullptr, false, &setAppInt<&EncAppOptions::chromaFormatIDC> },
  { "conformancewindowmode", nullptr, false, &setAppInt<&EncAppOptions::conformanceWindowMode> },
  { "cabaczerowordpadding", nullptr, false, &setEncBool<&EncCfg::cabacZeroWordPaddingEnabled> },
  { "mode", nullptr, false, &setEncMode },

  // Harmless Inter-only / sequence-metadata keys ignored in All-Intra mode
  { "fastsearch", nullptr, false, &ignoreOption },
  { "searchrange", nullptr, false, &ignoreOption },
  { "hadamardme", nullptr, false, &ignoreOption },
  { "fen", nullptr, false, &ignoreOption },
  { "fdm", nullptr, false, &ignoreOption },
  { "lastvalidframe", nullptr, false, &ignoreOption },

  // Tiles, WPP & Slices
  { "slicemode", nullptr, false, &setEncInt<&EncCfg::sliceMode> },
  { "sliceargument", nullptr, false, &setEncInt<&EncCfg::sliceArgument> },
  { "tileuniformspacing", nullptr, false, &setEncBool<&EncCfg::tileUniformSpacing> },
  { "numtilecolumnsminus1", nullptr, false, &setEncInt<&EncCfg::numTileColumnsMinus1> },
  { "numtilerowsminus1", nullptr, false, &setEncInt<&EncCfg::numTileRowsMinus1> },
  { "tilecolumnwidtharray", nullptr, false, &setEncUIntList<&EncCfg::tileColumnWidthArray> },
  { "tilerowheightarray", nullptr, false, &setEncUIntList<&EncCfg::tileRowHeightArray> },
  { "wavefrontsynchro", nullptr, false, &setEncBool<&EncCfg::waveFrontSynchro> },

  // Out-of-scope numeric options (enforced == 0)
  { "maxdeltaqp", nullptr, false, &rejectNonZeroInt },
  { "maxcudqpdepth", nullptr, false, &rejectNonZeroInt },
  { "deltaqprd", nullptr, false, &rejectNonZeroInt },
  { "deblockingfiltermetric", nullptr, false, &rejectNonZeroInt },
  { "scalinglist", nullptr, false, &rejectNonZeroInt },

  // Out-of-scope boolean options (enforced == false)
  { "pcmenabledflag", nullptr, false, &rejectTrueBool },
  { "transquantbypassenable", nullptr, false, &rejectTrueBool },
  { "cutransquantbypassflagforce", nullptr, false, &rejectTrueBool },

  // Companion keys for disabled out-of-scope features
  { "pcmlog2maxsize", nullptr, false, &ignoreOption },
  { "pcmlog2minsize", nullptr, false, &ignoreOption },
  { "pcminputbitdepthflag", nullptr, false, &ignoreOption },
  { "pcmfilterdisableflag", nullptr, false, &ignoreOption },
  { "scalinglistfile", nullptr, false, &ignoreOption },
};

const OptionDescriptor* findOptionByKey(const std::string& lowerKey)
{
  for (const auto& desc : kOptionTable)
  {
    if (lowerKey == desc.key)
    {
      return &desc;
    }
  }
  return nullptr;
}

const OptionDescriptor* findOptionByShortFlag(const std::string& flag)
{
  for (const auto& desc : kOptionTable)
  {
    if (desc.shortFlag != nullptr && flag == desc.shortFlag)
    {
      return &desc;
    }
  }
  return nullptr;
}

bool applyKeyValue(const std::string& keyRaw, const std::string& valRaw, EncAppOptions& opts, std::string& errMsg)
{
  errMsg.clear();
  const std::string       key  = toLower(trim(keyRaw));
  const std::string       val  = trim(valRaw);
  const OptionDescriptor* desc = findOptionByKey(key);
  if (desc == nullptr)
  {
    errMsg = "Unsupported or unknown config key: '" + keyRaw + "'";
    return false;
  }
  return desc->apply(opts, keyRaw, val, errMsg);
}

bool parseConfigFile(const std::string& path, EncAppOptions& opts, std::string& errMsg)
{
  std::error_code ec;
  if (std::filesystem::is_directory(path, ec))
  {
    errMsg = "Config file path is a directory: " + path;
    return false;
  }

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
  if (in.bad())
  {
    errMsg = "Failed reading config file: " + path;
    return false;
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
      const Int64 paddedW = (static_cast<Int64>(opts.enc.sourceWidth) / minMult + 1) * minMult;
      if (paddedW > std::numeric_limits<Int>::max())
      {
        errMsg = "Padded SourceWidth overflows 32-bit integer";
        return false;
      }
      opts.enc.confWinRight = static_cast<Int>(paddedW - opts.enc.sourceWidth);
      opts.enc.sourceWidth  = static_cast<Int>(paddedW);
    }
    if (opts.enc.sourceHeight % minMult != 0)
    {
      const Int64 paddedH = (static_cast<Int64>(opts.enc.sourceHeight) / minMult + 1) * minMult;
      if (paddedH > std::numeric_limits<Int>::max())
      {
        errMsg = "Padded SourceHeight overflows 32-bit integer";
        return false;
      }
      opts.enc.confWinBottom = static_cast<Int>(paddedH - opts.enc.sourceHeight);
      opts.enc.sourceHeight  = static_cast<Int>(paddedH);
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
      opts.configFiles.emplace_back(cfgPath);
    }
    else if (const OptionDescriptor* shortOpt = findOptionByShortFlag(arg))
    {
      const char* v = needValue(i, arg);
      if (!v) return false;
      errMsg.clear();
      const std::string valStr = shortOpt->rawCliVal ? std::string(v) : trim(v);
      if (!shortOpt->apply(opts, shortOpt->key, valStr, errMsg))
      {
        if (errMsg.empty()) errMsg = "Invalid value for option " + arg + " ('" + std::string(v) + "')";
        return false;
      }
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
