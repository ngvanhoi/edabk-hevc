/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncLib.h"

#include "BinEncoder.h"
#include "CommonLib/BenchCounters.h"
#include "CommonLib/BitStream.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/TrQuant.h"
#include "CtuStreamPipeline.h"
#include "EncCu.h"
#include "EncGOP.h"
#include "EncSampleAdaptiveOffset.h"
#include "EncSlice.h"
#include "FlatEncCu.h"
#include "VLCWriter.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace
{

Profile::Name parseProfileName(const std::string& name)
{
  if (name == "main")
  {
    return Profile::MAIN;
  }
  if (name == "main10")
  {
    return Profile::MAIN10;
  }
  if (name == "none")
  {
    return Profile::NONE;
  }
  return Profile::MAIN;
}

struct MainLevel
{
  const char* name;
  Level::Name idc;
  UInt64      maxLumaPs;
  UInt64      maxLumaSr;
};

const MainLevel* findMainLevel(std::string name)
{
  // HEVC Annex A, HM 20.0 mainLevelTierInfo. Level 8.5 is unavailable for Main.
  static constexpr MainLevel levels[] = {
    { "none", Level::NONE,            0,          0 },
    { "1",    Level::LEVEL1,      36864,     552960 },
    { "2",    Level::LEVEL2,     122880,    3686400 },
    { "2.1",  Level::LEVEL2_1,   245760,    7372800 },
    { "3",    Level::LEVEL3,     552960,   16588800 },
    { "3.1",  Level::LEVEL3_1,   983040,   33177600 },
    { "4",    Level::LEVEL4,    2228224,   66846720 },
    { "4.1",  Level::LEVEL4_1,  2228224,  133693440 },
    { "5",    Level::LEVEL5,    8912896,  267386880 },
    { "5.1",  Level::LEVEL5_1,  8912896,  534773760 },
    { "5.2",  Level::LEVEL5_2,  8912896, 1069547520 },
    { "6",    Level::LEVEL6,   35651584, 1069547520 },
    { "6.1",  Level::LEVEL6_1, 35651584, 2139095040 },
    { "6.2",  Level::LEVEL6_2, 35651584, 4278190080 },
    { "6.3",  Level::LEVEL6_3, 80216064, 4812963840 },
  };
  for (char& ch : name)
  {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  if (name == "0")
  {
    name = "none";
  }
  if (name.size() == 3 && name.substr(1) == ".0" && name[0] >= '1' && name[0] <= '6')
  {
    name.resize(1);
  }
  for (const auto& level : levels)
  {
    if (name == level.name)
    {
      return &level;
    }
  }
  return nullptr;
}

void copyFrameToOrgPlanes(const std::array<CPelBuf, MAX_NUM_COMPONENT>& src, Picture& pic)
{
  const Int numComps = static_cast<Int>(getNumberValidComponents(pic.chromaFormat));
  for (Int c = 0; c < numComps; ++c)
  {
    const CPelBuf&    srcBuf = src[c];
    PelBuf            dstBuf = pic.orgPlanes[c].view();
    const Int         w      = static_cast<Int>(dstBuf.width);
    const Int         h      = static_cast<Int>(dstBuf.height);
    const Int         copyW  = (srcBuf.buf != nullptr) ? std::min<Int>(w, static_cast<Int>(srcBuf.width)) : 0;
    const Int         copyH  = (srcBuf.buf != nullptr) ? std::min<Int>(h, static_cast<Int>(srcBuf.height)) : 0;

    if (copyW <= 0 || copyH <= 0)
    {
      for (Int y = 0; y < h; ++y)
      {
        std::memset(dstBuf.row(static_cast<uint32_t>(y)), 0, static_cast<size_t>(w) * sizeof(Pel));
      }
      pic.orgPlanes[c].copyAndExtendBorder(dstBuf);
      continue;
    }

    for (Int y = 0; y < copyH; ++y)
    {
      const Pel* srcRow = srcBuf.buf + static_cast<ptrdiff_t>(y) * srcBuf.stride;
      Pel*       dstRow = dstBuf.row(static_cast<uint32_t>(y));
      std::memcpy(dstRow, srcRow, static_cast<size_t>(copyW) * sizeof(Pel));
      for (Int x = copyW; x < w; ++x)
      {
        dstRow[x] = dstRow[copyW - 1];
      }
    }
    for (Int y = copyH; y < h; ++y)
    {
      const Pel* prevRow = dstBuf.row(static_cast<uint32_t>(copyH - 1));
      Pel*       dstRow  = dstBuf.row(static_cast<uint32_t>(y));
      std::memcpy(dstRow, prevRow, static_cast<size_t>(w) * sizeof(Pel));
    }
    pic.orgPlanes[c].copyAndExtendBorder(dstBuf);
  }
}

void copyRecPlanesToOutput(const Picture& src, Picture& dst)
{
  dst.prepareReconOutputFrom(src);
  dst.slices      = src.slices;
  dst.ctuSliceIdx = src.ctuSliceIdx;
  const Int numComps = static_cast<Int>(getNumberValidComponents(src.chromaFormat));
  for (Int c = 0; c < numComps; ++c)
  {
    const ComponentID comp   = ComponentID(c);
    const CPelBuf     srcBuf = src.recBuf(comp);
    PelBuf            dstBuf = dst.recBuf(comp);
    for (UInt y = 0; y < srcBuf.height; ++y)
    {
      std::memcpy(dstBuf.row(y), srcBuf.row(y), static_cast<size_t>(srcBuf.width) * sizeof(Pel));
    }
  }
}

NalUnitType resolveAllIntraNalType(Int poc, Int intraPeriod, Int decodingRefreshType)
{
  if (poc == 0)
  {
    return NAL_UNIT_CODED_SLICE_IDR_W_RADL;
  }
  if (decodingRefreshType != 3 && intraPeriod > 0 && (poc % intraPeriod) == 0)
  {
    if (decodingRefreshType == 1)
    {
      return NAL_UNIT_CODED_SLICE_CRA;
    }
    if (decodingRefreshType == 2)
    {
      return NAL_UNIT_CODED_SLICE_IDR_W_RADL;
    }
  }
  return NAL_UNIT_CODED_SLICE_TRAIL_R;
}

struct ModeFlagPolicy
{
  UInt effectiveTuMaxDepthIntra     = 1u;
  bool useRdoq                      = false;
  bool useRdoqTs                    = false;
  bool allowPictureLevelSaoDisable  = false;
};

ModeFlagPolicy resolveModeFlagPolicy(const EncCfg& cfg)
{
  if (cfg.mode == EncMode::Fast)
  {
    return { 1u, false, false, false };
  }
  return { cfg.quadtreeTUMaxDepthIntra, cfg.useRDOQ, cfg.useRDOQTS, true };
}

void populateSequenceAndPictureParams(const EncCfg&   cfg,
                                      VPSParams&      vps,
                                      SequenceParams& sps,
                                      PictureParams&  pps)
{
  sps = SequenceParams();
  sps.spsId                         = 0u;
  sps.vpsId                         = 0u;
  sps.ptl.profileSpace              = 0u;
  sps.ptl.tierFlag                  = Level::MAIN;
  sps.ptl.profileIdc                = parseProfileName(cfg.profile);
  sps.ptl.levelIdc                  = findMainLevel(cfg.level)->idc;
  sps.ptl.progressiveSourceFlag     = false;
  sps.ptl.interlacedSourceFlag      = false;
  sps.ptl.nonPackedConstraintFlag   = false;
  sps.ptl.frameOnlyConstraintFlag   = false;
  sps.picWidth                      = cfg.sourceWidth;
  sps.picHeight                     = cfg.sourceHeight;
  sps.confWinLeft                   = cfg.confWinLeft;
  sps.confWinRight                  = cfg.confWinRight;
  sps.confWinTop                    = cfg.confWinTop;
  sps.confWinBottom                 = cfg.confWinBottom;
  sps.chromaFormat                  = CHROMA_420;
  sps.bitDepths.recon[CHANNEL_TYPE_LUMA]   = cfg.internalBitDepth;
  sps.bitDepths.recon[CHANNEL_TYPE_CHROMA] = cfg.internalBitDepth;
  sps.bitsForPOC                    = 8u;
  sps.maxTLayers                    = 1u;
  sps.temporalIdNestingFlag         = true;
  sps.maxDecPicBuffering            = 1u;
  sps.numReorderPics                = 0u;
  sps.maxLatencyIncreasePlus1       = 0u;
  sps.ctuWidth                      = cfg.maxCUWidth;
  sps.ctuHeight                     = cfg.maxCUHeight;

  UInt uiAddCUDepth = 0u;
  while ((cfg.maxCUWidth >> cfg.maxPartitionDepth) > (1u << (cfg.quadtreeTULog2MinSize + uiAddCUDepth)))
  {
    ++uiAddCUDepth;
  }
  sps.maxTotalCUDepth =
    cfg.maxPartitionDepth + uiAddCUDepth + getMaxCUDepthOffset(CHROMA_420, cfg.quadtreeTULog2MinSize);
  sps.log2DiffMaxMinCodingBlockSize = cfg.maxPartitionDepth - 1u;
  sps.quadtreeTULog2MinSize         = cfg.quadtreeTULog2MinSize;
  sps.quadtreeTULog2MaxSize         = cfg.quadtreeTULog2MaxSize;
  sps.quadtreeTUMaxDepthInter = cfg.quadtreeTUMaxDepthInter;
  sps.quadtreeTUMaxDepthIntra = resolveModeFlagPolicy(cfg).effectiveTuMaxDepthIntra;
  sps.useAMP                        = cfg.useAMP;
  sps.numShortTermRefPicSets        = 2u;
  sps.spsTemporalMVPEnabled         = (cfg.tmvpModeId == 1 || cfg.tmvpModeId == 2);
  sps.useSAO                        = cfg.useSAO;
  sps.useStrongIntraSmoothing       = cfg.useStrongIntraSmoothing;
  sps.intraSmoothingDisabled        = false;
  sps.usePCM                        = false;
  sps.pcmFilterDisable              = false;
  sps.scalingListEnabled            = false;
  sps.transformSkipRotation         = false;
  sps.transformSkipContext          = false;
  sps.extendedPrecision             = false;
  sps.cabacBypassAlignment          = false;
  sps.persistentRiceAdaptation      = false;
  sps.maxLog2TrDynamicRange[CHANNEL_TYPE_LUMA]   = 15;
  sps.maxLog2TrDynamicRange[CHANNEL_TYPE_CHROMA] = 15;
  sps.qpBDOffset[CHANNEL_TYPE_LUMA]              = 0;
  sps.qpBDOffset[CHANNEL_TYPE_CHROMA]            = 0;

  pps = PictureParams();
  pps.ppsId                           = 0u;
  pps.spsId                           = 0u;
  pps.numRefIdxL0DefaultActive        = 4u;
  pps.numRefIdxL1DefaultActive        = 4u;
  pps.picInitQPMinus26                = 0;
  pps.sliceChromaQpFlag               = false;
  pps.constrainedIntraPred            = false;
  pps.signDataHidingEnabled           = cfg.useSignDataHiding;
  pps.useTransformSkip                = cfg.useTransformSkip;
  pps.log2MaxTransformSkipBlockSize   = cfg.log2MaxTransformSkipBlockSize;
  pps.useDQP                          = false;
  pps.transquantBypassEnabled         = false;
  pps.cabacInitPresent                = CABAC_INIT_PRESENT_FLAG;
  pps.loopFilterAcrossTilesEnabled    = cfg.lfCrossTileBoundaryFlag;
  pps.loopFilterAcrossSlicesEnabled   = cfg.lfCrossSliceBoundaryFlag;
  pps.dependentSliceSegmentsEnabled   = false;
  pps.entropyCodingSyncEnabled        = cfg.waveFrontSynchro;
  pps.tileUniformSpacing              = cfg.tileUniformSpacing;
  pps.numTileColumnsMinus1            = cfg.numTileColumnsMinus1;
  pps.numTileRowsMinus1               = cfg.numTileRowsMinus1;
  if (!cfg.tileUniformSpacing && (cfg.numTileColumnsMinus1 > 0 || cfg.numTileRowsMinus1 > 0))
  {
    pps.tileColumnWidths.assign(cfg.tileColumnWidthArray.begin(),
                                cfg.tileColumnWidthArray.begin() + std::min<size_t>(cfg.tileColumnWidthArray.size(), static_cast<size_t>(cfg.numTileColumnsMinus1)));
    pps.tileRowHeights.assign(cfg.tileRowHeightArray.begin(),
                              cfg.tileRowHeightArray.begin() + std::min<size_t>(cfg.tileRowHeightArray.size(), static_cast<size_t>(cfg.numTileRowsMinus1)));
  }
  pps.deblockingFilterOverrideEnabled = !cfg.loopFilterOffsetInPPS;
  pps.picDisableDeblockingFilter      = cfg.loopFilterDisable;
  pps.betaOffsetDiv2                  = pps.picDisableDeblockingFilter ? 0 : cfg.loopFilterBetaOffsetDiv2;
  pps.tcOffsetDiv2                    = pps.picDisableDeblockingFilter ? 0 : cfg.loopFilterTcOffsetDiv2;
  pps.deblockingFilterControlPresent  = pps.deblockingFilterOverrideEnabled ||
                                        pps.picDisableDeblockingFilter ||
                                        pps.betaOffsetDiv2 != 0 ||
                                        pps.tcOffsetDiv2 != 0;
  pps.chromaQpOffset[COMPONENT_Y]     = 0;
  pps.chromaQpOffset[COMPONENT_Cb]    = 0;
  pps.chromaQpOffset[COMPONENT_Cr]    = 0;

  vps = VPSParams();
  vps.vpsId                  = 0u;
  vps.maxTLayers             = sps.maxTLayers;
  vps.temporalIdNestingFlag  = sps.temporalIdNestingFlag;
  vps.ptl                    = sps.ptl;
  vps.maxDecPicBuffering     = sps.maxDecPicBuffering;
  vps.numReorderPics         = sps.numReorderPics;
  vps.maxLatencyIncreasePlus1 = sps.maxLatencyIncreasePlus1;
}

UInt calculateSliceEndCtuTsAddr(const Picture& pic, const PictureParams& pps, UInt startTs, Int sliceMode, Int sliceArgument)
{
  const UInt numCtus = pic.numCtus;
  UInt       endTs   = numCtus;

  if (sliceMode == 1)
  {
    const UInt inc = static_cast<UInt>(sliceArgument);
    endTs          = (inc < numCtus && startTs < numCtus - inc) ? (startTs + inc) : numCtus;
  }
  else if (sliceMode == 3)
  {
    const UInt startRs        = pic.ctuTsToRsAddrMap[startTs];
    const UInt startTileIdx   = pic.tileIdxMap[startRs];
    const UInt tileTotalCount = static_cast<UInt>(pic.tiles.size());
    const UInt remainingTiles = (startTileIdx < tileTotalCount) ? (tileTotalCount - startTileIdx) : 0u;
    const UInt tilesToTake    = std::min<UInt>(static_cast<UInt>(sliceArgument), remainingTiles);
    UInt       ctuInc         = 0u;
    for (UInt tOff = 0u; tOff < tilesToTake; ++tOff)
    {
      const UInt tIdx = startTileIdx + tOff;
      ctuInc += pic.tiles[tIdx].widthInCtus * pic.tiles[tIdx].heightInCtus;
    }
    endTs = (ctuInc < numCtus && startTs < numCtus - ctuInc) ? (startTs + ctuInc) : numCtus;
  }

  const bool tilesEnabled = (pps.numTileColumnsMinus1 > 0 || pps.numTileRowsMinus1 > 0);
  const bool wppEnabled   = pps.entropyCodingSyncEnabled;
  if (sliceMode == 1 && tilesEnabled)
  {
    const UInt      startRs       = pic.ctuTsToRsAddrMap[startTs];
    const UInt      startTileIdx  = pic.tileIdxMap[startRs];
    const TileInfo& tile          = pic.tiles[startTileIdx];
    const UInt      tileStartTs   = pic.ctuRsToTsAddrMap[tile.firstCtuRsAddr];
    const UInt      tileEndTs     = tileStartTs + tile.widthInCtus * tile.heightInCtus;
    if (tileEndTs < endTs)
    {
      endTs = tileEndTs;
    }
  }
  else if (sliceMode == 1 && wppEnabled && (startTs % pic.widthInCtus) != 0u)
  {
    const UInt rowEndTs = startTs - (startTs % pic.widthInCtus) + pic.widthInCtus;
    if (rowEndTs < endTs)
    {
      endTs = rowEndTs;
    }
  }
  return endTs;
}

} // namespace

struct EncLib::Impl
{
  EncCfg                  cfg;
  bool                    initialized = false;
  VPSParams               vps;
  SequenceParams          sps;
  PictureParams           pps;
  TrQuant                 trQuant;
  RdCost                  rdCost;
  CabacRdState            cabacRd;
  StaticRateTable          staticRateTable;
  Int                      staticRateTableQp = -1;
  std::unique_ptr<EncCu>     encCu;
  std::unique_ptr<FlatEncCu> flatEncCu;
  std::unique_ptr<CtuStreamPipeline> ctuStreamPipeline;
  EncSampleAdaptiveOffset sao;
  EncSlice                encSlice;
  EncGOP                  encGop;
  BinEncoder              binEncoder;
  Picture                 pic;
  Int                     lastIDR = 0;
};

EncLib::EncLib() : m_impl(std::make_unique<Impl>()) {}
EncLib::~EncLib()
{
  destroy();
}

bool validateEncCfg(const EncCfg& cfg, std::string& errMsg)
{
  errMsg.clear();
  if (cfg.mode != EncMode::Exact && cfg.mode != EncMode::Fast)
  {
    errMsg = "Unsupported EncMode";
    return false;
  }
  if (cfg.mode == EncMode::Fast && cfg.fastRmdMode != FastRmdMode::Full35 && cfg.fastRmdMode != FastRmdMode::Gradient10)
  {
    errMsg = "Unsupported FastRmdMode";
    return false;
  }
  if (cfg.mode == EncMode::Fast &&
      cfg.fastQuantMode != FastQuantMode::FullRdoq &&
      cfg.fastQuantMode != FastQuantMode::DirectParallelRdoq)
  {
    errMsg = "Unsupported FastQuantMode";
    return false;
  }
  if (cfg.sourceWidth <= 0 || cfg.sourceHeight <= 0)
  {
    errMsg = "SourceWidth and SourceHeight must be > 0";
    return false;
  }
  if ((cfg.sourceWidth & 1) != 0 || (cfg.sourceHeight & 1) != 0)
  {
    errMsg = "SourceWidth and SourceHeight must be even for 4:2:0 chroma format";
    return false;
  }
  constexpr Int    kMaxSupportedDim         = 16384;
  constexpr UInt64 kMaxSupportedLumaSamples = 35651584ull;
  if (cfg.sourceWidth > kMaxSupportedDim || cfg.sourceHeight > kMaxSupportedDim
      || static_cast<UInt64>(cfg.sourceWidth) * static_cast<UInt64>(cfg.sourceHeight) > kMaxSupportedLumaSamples)
  {
    errMsg = "Picture dimensions exceed maximum supported size (16384 max dim, 35651584 max luma samples)";
    return false;
  }
  if (cfg.confWinLeft < 0 || cfg.confWinRight < 0 || cfg.confWinTop < 0 || cfg.confWinBottom < 0
      || (cfg.confWinLeft & 1) != 0 || (cfg.confWinRight & 1) != 0
      || (cfg.confWinTop & 1) != 0 || (cfg.confWinBottom & 1) != 0)
  {
    errMsg = "Conformance window offsets must be non-negative and even for 4:2:0 chroma format";
    return false;
  }
  if (static_cast<Int64>(cfg.confWinLeft) + cfg.confWinRight >= cfg.sourceWidth
      || static_cast<Int64>(cfg.confWinTop) + cfg.confWinBottom >= cfg.sourceHeight)
  {
    errMsg = "Conformance window offsets exceed picture dimensions";
    return false;
  }
  if (cfg.framesToBeEncoded <= 0)
  {
    errMsg = "FramesToBeEncoded must be > 0";
    return false;
  }
  if (cfg.frameRate <= 0)
  {
    errMsg = "FrameRate must be > 0";
    return false;
  }
  if (cfg.qp < 0 || cfg.qp > 51)
  {
    errMsg = "QP must be in [0, 51]";
    return false;
  }
  if (cfg.loopFilterBetaOffsetDiv2 < -6 || cfg.loopFilterBetaOffsetDiv2 > 6
      || cfg.loopFilterTcOffsetDiv2 < -6 || cfg.loopFilterTcOffsetDiv2 > 6)
  {
    errMsg = "LoopFilterBetaOffset_div2 and LoopFilterTcOffset_div2 must be in [-6, 6]";
    return false;
  }
  if (!std::isfinite(cfg.saoEncodingRate) || cfg.saoEncodingRate < 0.0 || cfg.saoEncodingRate > 1.0
      || !std::isfinite(cfg.saoEncodingRateChroma) || cfg.saoEncodingRateChroma < 0.0
      || cfg.saoEncodingRateChroma > 1.0)
  {
    errMsg = "SAOEncodingRate and SAOEncodingRateChroma must be finite and in [0, 1]";
    return false;
  }
  if (cfg.decodingRefreshType < 0 || cfg.decodingRefreshType > 2)
  {
    errMsg = "EncLib currently supports DecodingRefreshType in [0, 2] only";
    return false;
  }
  if (cfg.profile != "main")
  {
    errMsg = "EncLib currently supports Profile=main only (got '" + cfg.profile + "')";
    return false;
  }
  const MainLevel* level = findMainLevel(cfg.level);
  if (!level)
  {
    errMsg = "Unsupported Level '" + cfg.level + "' for Main profile";
    return false;
  }
  if (level->idc != Level::NONE)
  {
    const UInt64 w = cfg.sourceWidth;
    const UInt64 h = cfg.sourceHeight;
    if (w * h > level->maxLumaPs || w * w > 8 * level->maxLumaPs || h * h > 8 * level->maxLumaPs ||
        w * h > level->maxLumaSr / cfg.frameRate)
    {
      errMsg = "Coded picture size or frame rate exceeds Level " + cfg.level;
      return false;
    }
  }
  if (cfg.tmvpModeId < 0 || cfg.tmvpModeId > 2)
  {
    errMsg = "TMVPMode must be in [0, 2]";
    return false;
  }
  if (cfg.internalBitDepth != 8)
  {
    errMsg = "EncLib currently supports 8-bit internal bit depth only";
    return false;
  }
  if (cfg.gopSize != 1 || cfg.intraPeriod != 1)
  {
    errMsg = "EncLib currently supports All-Intra (GOPSize=1, IntraPeriod=1) only";
    return false;
  }
  if (cfg.maxCUWidth != 64u || cfg.maxCUHeight != 64u)
  {
    errMsg = "EncLib currently supports 64x64 CTU (MaxCUWidth=64, MaxCUHeight=64) only";
    return false;
  }
  if (cfg.maxPartitionDepth < 1u || cfg.maxPartitionDepth > 4u)
  {
    errMsg = "MaxPartitionDepth must be in [1, 4]";
    return false;
  }
  const UInt log2MinCuSize = 6u - (cfg.maxPartitionDepth - 1u);
  if (cfg.quadtreeTULog2MinSize < 2u || cfg.quadtreeTULog2MinSize > 5u
      || cfg.quadtreeTULog2MinSize >= log2MinCuSize)
  {
    errMsg = "QuadtreeTULog2MinSize must be in [2, 5] and strictly smaller than log2(MinCUSize)";
    return false;
  }
  if (cfg.quadtreeTULog2MaxSize < cfg.quadtreeTULog2MinSize || cfg.quadtreeTULog2MaxSize > 5u)
  {
    errMsg = "QuadtreeTULog2MaxSize must be in [QuadtreeTULog2MinSize, 5]";
    return false;
  }
  const UInt maxTuDepthBound = (6u - cfg.quadtreeTULog2MinSize) + 1u;
  if (cfg.quadtreeTUMaxDepthIntra < 1u || cfg.quadtreeTUMaxDepthIntra > maxTuDepthBound
      || cfg.quadtreeTUMaxDepthInter < 1u || cfg.quadtreeTUMaxDepthInter > maxTuDepthBound)
  {
    errMsg = "QuadtreeTUMaxDepthIntra/Inter must be in [1, " + std::to_string(maxTuDepthBound) + "]";
    return false;
  }
  if (cfg.log2MaxTransformSkipBlockSize != 2u)
  {
    errMsg = "EncLib currently supports TransformSkipLog2MaxSize=2 (4x4) only";
    return false;
  }

  const Int minCuSize = static_cast<Int>(cfg.maxCUHeight >> (cfg.maxPartitionDepth - 1u));
  const Int minMult   = std::max(8, minCuSize);
  if ((cfg.sourceWidth % minMult) != 0 || (cfg.sourceHeight % minMult) != 0)
  {
    errMsg = "Picture width/height must be a multiple of " + std::to_string(minMult)
           + " (or use --ConformanceWindowMode=1)";
    return false;
  }

  if (cfg.sliceMode != 0 && cfg.sliceMode != 1 && cfg.sliceMode != 3)
  {
    errMsg = "EncLib currently supports SliceMode 0, 1, or 3 only";
    return false;
  }
  if (cfg.sliceMode != 0 && cfg.sliceArgument < 1)
  {
    errMsg = "SliceArgument must be >= 1 when SliceMode != 0";
    return false;
  }
  if (cfg.numTileColumnsMinus1 < 0 || cfg.numTileRowsMinus1 < 0)
  {
    errMsg = "NumTileColumnsMinus1 and NumTileRowsMinus1 must be >= 0";
    return false;
  }

  const bool tilesEnabled = (cfg.numTileColumnsMinus1 > 0 || cfg.numTileRowsMinus1 > 0);
  if (tilesEnabled && cfg.waveFrontSynchro)
  {
    errMsg = "Tiles and WaveFrontSynchro (WPP) cannot be enabled together in Main profile";
    return false;
  }

  if (tilesEnabled)
  {
    const UInt widthInCtus  = (static_cast<UInt>(cfg.sourceWidth) + cfg.maxCUWidth - 1u) / cfg.maxCUWidth;
    const UInt heightInCtus = (static_cast<UInt>(cfg.sourceHeight) + cfg.maxCUHeight - 1u) / cfg.maxCUHeight;
    if (static_cast<UInt>(cfg.numTileColumnsMinus1) >= widthInCtus)
    {
      errMsg = "NumTileColumnsMinus1 must be < picture width in CTUs";
      return false;
    }
    if (static_cast<UInt>(cfg.numTileRowsMinus1) >= heightInCtus)
    {
      errMsg = "NumTileRowsMinus1 must be < picture height in CTUs";
      return false;
    }
    const UInt numCols      = static_cast<UInt>(cfg.numTileColumnsMinus1) + 1u;
    const UInt numRows      = static_cast<UInt>(cfg.numTileRowsMinus1) + 1u;
    const UInt minTileW     = 256u / cfg.maxCUWidth;
    const UInt minTileH     = 64u / cfg.maxCUHeight;

    if (cfg.tileUniformSpacing)
    {
      for (UInt c = 0; c < numCols; ++c)
      {
        const UInt colW = ((c + 1u) * widthInCtus) / numCols - (c * widthInCtus) / numCols;
        if (colW < minTileW)
        {
          errMsg = "Uniform tile column width (" + std::to_string(colW) + " CTUs) must be >= " + std::to_string(minTileW);
          return false;
        }
      }
      for (UInt r = 0; r < numRows; ++r)
      {
        const UInt rowH = ((r + 1u) * heightInCtus) / numRows - (r * heightInCtus) / numRows;
        if (rowH < minTileH)
        {
          errMsg = "Uniform tile row height (" + std::to_string(rowH) + " CTUs) must be >= " + std::to_string(minTileH);
          return false;
        }
      }
    }
    else
    {
      if (cfg.numTileColumnsMinus1 > 0)
      {
        if (cfg.tileColumnWidthArray.size() != static_cast<size_t>(cfg.numTileColumnsMinus1))
        {
          errMsg = "TileColumnWidthArray must contain exactly NumTileColumnsMinus1 entries";
          return false;
        }
        UInt64 sumW = 0u;
        for (UInt w : cfg.tileColumnWidthArray)
        {
          if (w < minTileW)
          {
            errMsg = "Each tile column width must be >= " + std::to_string(minTileW) + " CTUs";
            return false;
          }
          sumW += static_cast<UInt64>(w);
          if (sumW >= static_cast<UInt64>(widthInCtus))
          {
            errMsg = "TileColumnWidthArray sum leaves < " + std::to_string(minTileW) + " CTUs for last column";
            return false;
          }
        }
        if ((static_cast<UInt64>(widthInCtus) - sumW) < static_cast<UInt64>(minTileW))
        {
          errMsg = "TileColumnWidthArray sum leaves < " + std::to_string(minTileW) + " CTUs for last column";
          return false;
        }
      }
      else if (widthInCtus < minTileW)
      {
        errMsg = "Picture width in CTUs must be >= " + std::to_string(minTileW) + " when tiles are enabled";
        return false;
      }

      if (cfg.numTileRowsMinus1 > 0)
      {
        if (cfg.tileRowHeightArray.size() != static_cast<size_t>(cfg.numTileRowsMinus1))
        {
          errMsg = "TileRowHeightArray must contain exactly NumTileRowsMinus1 entries";
          return false;
        }
        UInt64 sumH = 0u;
        for (UInt h : cfg.tileRowHeightArray)
        {
          if (h < minTileH)
          {
            errMsg = "Each tile row height must be >= " + std::to_string(minTileH) + " CTUs";
            return false;
          }
          sumH += static_cast<UInt64>(h);
          if (sumH >= static_cast<UInt64>(heightInCtus))
          {
            errMsg = "TileRowHeightArray sum leaves < " + std::to_string(minTileH) + " CTUs for last row";
            return false;
          }
        }
        if ((static_cast<UInt64>(heightInCtus) - sumH) < static_cast<UInt64>(minTileH))
        {
          errMsg = "TileRowHeightArray sum leaves < " + std::to_string(minTileH) + " CTUs for last row";
          return false;
        }
      }
      else if (heightInCtus < minTileH)
      {
        errMsg = "Picture height in CTUs must be >= " + std::to_string(minTileH) + " when tiles are enabled";
        return false;
      }
    }
  }
  const ModeFlagPolicy policy = resolveModeFlagPolicy(cfg);
  if (cfg.useSAO && cfg.testSAODisableAtPictureLevel && !policy.allowPictureLevelSaoDisable)
  {
    errMsg = "TestSAODisableAtPictureLevel=1 with SAO=1 requires 2-pass picture-level SAO and is unsupported in --mode=fast; use --mode=exact or set --TestSAODisableAtPictureLevel=0";
    return false;
  }
  return true;
}

bool EncLib::init(const EncCfg& cfg, std::string* errMsg)
{
  std::string localErr;
  if (!validateEncCfg(cfg, localErr))
  {
    if (errMsg)
    {
      *errMsg = localErr;
    }
    return false;
  }
  if (errMsg)
  {
    errMsg->clear();
  }

  destroy();
  m_impl->cfg = cfg;

  populateSequenceAndPictureParams(cfg, m_impl->vps, m_impl->sps, m_impl->pps);

  const ModeFlagPolicy policy = resolveModeFlagPolicy(cfg);
  m_impl->trQuant.init(1u << cfg.quadtreeTULog2MaxSize,
                       policy.useRdoq,
                       policy.useRdoqTs,
                       false,
                       cfg.useTransformSkipFast);
  m_impl->trQuant.setUseScalingList(false);
  m_impl->trQuant.setFlatScalingList(m_impl->sps.maxLog2TrDynamicRange, m_impl->sps.bitDepths);

  if (cfg.mode == EncMode::Fast)
  {
    m_impl->flatEncCu = std::make_unique<FlatEncCu>(
      m_impl->trQuant, m_impl->staticRateTable, true, cfg.fastRmdMode, cfg.fastQuantMode);
    m_impl->staticRateTableQp = -1;
    m_impl->ctuStreamPipeline = std::make_unique<CtuStreamPipeline>();
    m_impl->ctuStreamPipeline->init(m_impl->sps, m_impl->pps, cfg);
    m_impl->pic.createStreaming(m_impl->sps, m_impl->pps);
  }
  else
  {
    m_impl->cabacRd.resize(m_impl->sps.maxTotalCUDepth);
    m_impl->encCu = std::make_unique<EncCu>(m_impl->trQuant,
                                            m_impl->rdCost,
                                            m_impl->sps.ctuWidth,
                                            m_impl->sps.maxTotalCUDepth,
                                            cfg.fastUDIUseMPM,
                                            0u);
    m_impl->pic.create(m_impl->sps, m_impl->pps);

    if (cfg.useSAO)
    {
      m_impl->sao.create(cfg.sourceWidth, cfg.sourceHeight, CHROMA_420, cfg.maxCUWidth, cfg.maxCUHeight, 0, 0);
      m_impl->sao.createEncData(cfg.saoLcuBoundary);
    }
  }

  m_impl->lastIDR     = 0;
  m_impl->initialized = true;
  return true;
}

void EncLib::destroy()
{
  if (!m_impl || !m_impl->initialized)
  {
    return;
  }
  m_impl->sao.destroyEncData();
  m_impl->sao.destroy();
  m_impl->ctuStreamPipeline.reset();
  m_impl->pic.destroy();
  m_impl->encCu.reset();
  m_impl->flatEncCu.reset();
  m_impl->initialized = false;
}

void EncLib::encodePicture(Int                                           poc,
                           const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                           std::vector<NalUnitPacket>&                   outAccessUnit,
                           Picture&                                      outRecPic,
                           EncFrameStats*                                outStats)
{
  assert(m_impl->initialized);
  outAccessUnit.clear();

  const EncCfg&     cfg     = m_impl->cfg;
  const NalUnitType nalType = resolveAllIntraNalType(poc, cfg.intraPeriod, cfg.decodingRefreshType);
  if (nalType == NAL_UNIT_CODED_SLICE_IDR_W_RADL || nalType == NAL_UNIT_CODED_SLICE_IDR_N_LP)
  {
    m_impl->lastIDR = poc;
  }

  Picture& pic = m_impl->pic;
  pic.resetForNewFrame(m_impl->sps, m_impl->pps);
  EDABK_BENCH_BEGIN_FRAME(static_cast<uint32_t>(pic.tiles.size()));

  Slice templateSlice                  = pic.slice(0);
  templateSlice.poc                    = poc;
  templateSlice.lastIDR                = m_impl->lastIDR;
  templateSlice.sliceIdx               = 0u;
  templateSlice.sliceQp                = cfg.qp;
  templateSlice.depth                  = 0;
  templateSlice.sliceType              = I_SLICE;
  templateSlice.encCABACTableIdx       = I_SLICE;
  templateSlice.nalUnitType            = nalType;
  templateSlice.tLayer                 = 0u;
  // HM mode 2 disables TMVP on the first GOP entry, which is every All-Intra picture.
  templateSlice.enableTMVPFlag         = (cfg.tmvpModeId == 1);
  templateSlice.lfCrossSliceBoundaryFlag       = m_impl->pps.loopFilterAcrossSlicesEnabled;
  templateSlice.deblockingFilterOverrideFlag   = m_impl->pps.deblockingFilterControlPresent ? m_impl->pps.deblockingFilterOverrideEnabled : false;
  templateSlice.deblockingFilterDisable        = m_impl->pps.picDisableDeblockingFilter;
  templateSlice.deblockingFilterBetaOffsetDiv2 = m_impl->pps.betaOffsetDiv2;
  templateSlice.deblockingFilterTcOffsetDiv2   = m_impl->pps.tcOffsetDiv2;

  if (cfg.mode == EncMode::Exact)
  {
    const Double dLambda  = 0.57 * std::pow(2.0, (static_cast<Double>(cfg.qp) - 12.0) / 3.0);
    const Int    qpcCb    = (cfg.qp < 0) ? cfg.qp : getScaledChromaQP(cfg.qp, CHROMA_420);
    const Int    qpcCr    = qpcCb;
    const Double weightCb = std::pow(2.0, static_cast<Double>(cfg.qp - qpcCb) / 3.0);
    const Double weightCr = std::pow(2.0, static_cast<Double>(cfg.qp - qpcCr) / 3.0);

    m_impl->rdCost.setCostMode(COST_STANDARD_LOSSY);
    m_impl->rdCost.setLambda(dLambda, m_impl->sps.bitDepths);
    m_impl->rdCost.setFrameLambda(dLambda);
    m_impl->rdCost.setDistortionWeight(COMPONENT_Y, 1.0);
    m_impl->rdCost.setDistortionWeight(COMPONENT_Cb, weightCb);
    m_impl->rdCost.setDistortionWeight(COMPONENT_Cr, weightCr);

    templateSlice.lambdas[COMPONENT_Y]  = dLambda;
    templateSlice.lambdas[COMPONENT_Cb] = dLambda / weightCb;
    templateSlice.lambdas[COMPONENT_Cr] = dLambda / weightCr;
    m_impl->trQuant.setLambdas(templateSlice.lambdas);
  }
  else
  {
    if (m_impl->staticRateTableQp != cfg.qp)
    {
      m_impl->staticRateTable.initForIntraQp(cfg.qp);
      m_impl->staticRateTableQp = cfg.qp;
    }
  }

  pic.slices.clear();
  for (UInt startTs = 0u, sIdx = 0u; startTs < pic.numCtus; ++sIdx)
  {
    const UInt endTs = calculateSliceEndCtuTsAddr(pic, m_impl->pps, startTs, cfg.sliceMode, cfg.sliceArgument);
    assert(endTs > startTs && endTs <= pic.numCtus);

    Slice s                        = templateSlice;
    s.sliceIdx                     = sIdx;
    s.sliceCurStartCtuTsAddr       = startTs;
    s.sliceCurEndCtuTsAddr         = endTs;
    s.sliceSegmentCurStartCtuTsAddr = startTs;
    s.sliceSegmentCurStartCtuRsAddr = pic.ctuTsToRsAddrMap[startTs];
    s.sliceSegmentCurEndCtuTsAddr  = endTs;
    s.dependentSliceSegmentFlag    = false;
    pic.slices.push_back(s);

    for (UInt ts = startTs; ts < endTs; ++ts)
    {
      pic.ctuSliceIdx[pic.ctuTsToRsAddrMap[ts]] = sIdx;
    }
    startTs = endTs;
  }

  const bool writePS = (poc == 0) || (cfg.reWriteParamSetsFlag && pic.slice(0).isIRAP());
  if (writePS)
  {
    OutputBitstream psBs;
    VLCWriter       vlc(&psBs);

    psBs.clear();
    vlc.codeVPS(m_impl->vps);
    outAccessUnit.push_back(writeNaluContent(NAL_UNIT_VPS, psBs.getByteStream()));

    psBs.clear();
    vlc.codeSPS(m_impl->sps);
    outAccessUnit.push_back(writeNaluContent(NAL_UNIT_SPS, psBs.getByteStream()));

    psBs.clear();
    vlc.codePPS(m_impl->pps);
    outAccessUnit.push_back(writeNaluContent(NAL_UNIT_PPS, psBs.getByteStream()));
  }

  std::size_t totalBinsInNalUnits     = 0u;
  std::size_t totalBytesInVclNalUnits = 0u;

  if (cfg.mode == EncMode::Fast)
  {
    assert(m_impl->ctuStreamPipeline != nullptr);
    assert(m_impl->flatEncCu != nullptr);
    m_impl->ctuStreamPipeline->encodeFrame(pic,
                                           orgFrame,
                                           *m_impl->flatEncCu,
                                           m_impl->encSlice,
                                           m_impl->binEncoder,
                                           m_impl->staticRateTable,
                                           outAccessUnit,
                                           outRecPic,
                                           totalBinsInNalUnits,
                                           totalBytesInVclNalUnits);

    applyCabacZeroWordPadding(pic.slice(0).sps,
                              totalBinsInNalUnits,
                              totalBytesInVclNalUnits,
                              outAccessUnit.back().nalUnitData,
                              cfg.cabacZeroWordPaddingEnabled);
  }
  else
  {
    copyFrameToOrgPlanes(orgFrame, pic);

    assert(m_impl->encCu != nullptr);
    for (size_t sIdx = 0; sIdx < pic.slices.size(); ++sIdx)
    {
      m_impl->encSlice.compressSlice(pic, sIdx, *m_impl->encCu, m_impl->cabacRd);
    }
    if (cfg.useSAO && cfg.saoLcuBoundary)
    {
      m_impl->encGop.runPreDbfSaoStats(pic, m_impl->sao);
    }

    Bool sliceSaoEnabled[MAX_NUM_COMPONENT] = { false, false, false };
    m_impl->encGop.runInLoopFilters(pic,
                                    m_impl->sao,
                                    cfg.useSAO,
                                    cfg.saoLcuBoundary,
                                    cfg.testSAODisableAtPictureLevel,
                                    cfg.saoEncodingRate,
                                    cfg.saoEncodingRateChroma,
                                    sliceSaoEnabled);

    const Int numSubstreamCols = m_impl->pps.numTileColumnsMinus1 + 1;
    const Int numSubstreamRows = m_impl->pps.entropyCodingSyncEnabled
                                   ? static_cast<Int>(pic.heightInCtus)
                                   : (m_impl->pps.numTileRowsMinus1 + 1);
    std::vector<OutputBitstream> substreams(static_cast<size_t>(numSubstreamCols) * static_cast<size_t>(numSubstreamRows));

    for (size_t sIdx = 0; sIdx < pic.slices.size(); ++sIdx)
    {
      for (OutputBitstream& sb : substreams)
      {
        sb.clear();
      }

      UInt numBinsCoded = 0u;
      m_impl->encGop.encodeSliceBitstream(pic, sIdx, m_impl->encSlice, m_impl->binEncoder, substreams.data(), numBinsCoded);
      totalBinsInNalUnits += numBinsCoded;

      const Slice&    curSlice = pic.slice(sIdx);
      OutputBitstream sliceBs;
      VLCWriter       vlc(&sliceBs);
      vlc.codeSliceHeader(curSlice);
      vlc.writeByteAlignment();

      const UInt   firstSubstream      = pic.substreamForCtuAddr(curSlice.sliceSegmentCurStartCtuTsAddr, false, curSlice);
      const size_t numSubstreamsToCode = curSlice.substreamSizes.size() + 1u;
      for (size_t i = 0; i < numSubstreamsToCode; ++i)
      {
        const OutputBitstream& sub = substreams[static_cast<size_t>(firstSubstream) + i];
        sliceBs.appendBytes(sub.getFIFO().data(), sub.getByteStreamLength());
      }

      NalUnitPacket slicePkt = writeNaluContent(curSlice.nalUnitType, sliceBs.getByteStream(), curSlice.tLayer, 0u);
      totalBytesInVclNalUnits += slicePkt.nalUnitData.size();
      outAccessUnit.push_back(std::move(slicePkt));
    }

    applyCabacZeroWordPadding(pic.slice(0).sps,
                              totalBinsInNalUnits,
                              totalBytesInVclNalUnits,
                              outAccessUnit.back().nalUnitData,
                              cfg.cabacZeroWordPaddingEnabled);

    copyRecPlanesToOutput(pic, outRecPic);
  }

  if (outStats != nullptr)
  {
    UInt64 totalBits = 0u;
    for (const auto& pkt : outAccessUnit)
    {
      totalBits += static_cast<UInt64>(pkt.nalUnitData.size()) * 8u;
    }
    outStats->poc         = poc;
    outStats->nalUnitType = pic.slice(0).nalUnitType;
    outStats->qp          = pic.slice(0).sliceQp;
    outStats->bits        = totalBits;
  }
}

const VPSParams& EncLib::vps() const
{
  return m_impl->vps;
}

const SequenceParams& EncLib::sps() const
{
  return m_impl->sps;
}

const PictureParams& EncLib::pps() const
{
  return m_impl->pps;
}
