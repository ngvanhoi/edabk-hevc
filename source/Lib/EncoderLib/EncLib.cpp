/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncLib.h"

#include "BinEncoder.h"
#include "CommonLib/BitStream.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/TrQuant.h"
#include "EncCu.h"
#include "EncGOP.h"
#include "EncSampleAdaptiveOffset.h"
#include "EncSlice.h"
#include "TurboEncCu.h"
#include "VLCWriter.h"

#include <algorithm>
#include <cassert>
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

Level::Name parseLevelName(const std::string& name)
{
  if (name == "none" || name == "0")
  {
    return Level::NONE;
  }
  struct MapEntry
  {
    const char* key;
    Level::Name val;
  };
  static const MapEntry table[] = {
    { "1", Level::LEVEL1 },     { "1.0", Level::LEVEL1 },   { "2", Level::LEVEL2 },
    { "2.0", Level::LEVEL2 },   { "2.1", Level::LEVEL2_1 }, { "3", Level::LEVEL3 },
    { "3.0", Level::LEVEL3 },   { "3.1", Level::LEVEL3_1 }, { "4", Level::LEVEL4 },
    { "4.0", Level::LEVEL4 },   { "4.1", Level::LEVEL4_1 }, { "5", Level::LEVEL5 },
    { "5.0", Level::LEVEL5 },   { "5.1", Level::LEVEL5_1 }, { "5.2", Level::LEVEL5_2 },
    { "6", Level::LEVEL6 },     { "6.0", Level::LEVEL6 },   { "6.1", Level::LEVEL6_1 },
    { "6.2", Level::LEVEL6_2 }, { "6.3", Level::LEVEL6_3 }, { "8.5", Level::LEVEL8_5 },
  };
  for (const auto& e : table)
  {
    if (name == e.key)
    {
      return e.val;
    }
  }
  return Level::NONE;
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
    const Int         copyW  = std::min<Int>(w, static_cast<Int>(srcBuf.width));
    const Int         copyH  = std::min<Int>(h, static_cast<Int>(srcBuf.height));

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
  dst.create(src.slice(0).sps, src.slice(0).pps);
  dst.slices = src.slices;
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
  sps.ptl.levelIdc                  = parseLevelName(cfg.level);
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
  sps.quadtreeTUMaxDepthInter       = cfg.quadtreeTUMaxDepthInter;
  sps.quadtreeTUMaxDepthIntra       = (cfg.mode == EncMode::Turbo) ? 1u : cfg.quadtreeTUMaxDepthIntra;
  sps.useAMP                        = cfg.useAMP;
  sps.numShortTermRefPicSets        = 2u;
  sps.spsTemporalMVPEnabled         = (cfg.tmvpModeId == 1);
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
  pps.entropyCodingSyncEnabled        = false;
  pps.numTileColumnsMinus1            = 0;
  pps.numTileRowsMinus1               = 0;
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
  TurboRateTable          turboRateTable;
  Int                     turboRateTableQp = -1;
  std::unique_ptr<EncCu>      encCu;
  std::unique_ptr<TurboEncCu> turboEncCu;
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
  if (cfg.mode != EncMode::Exact && cfg.mode != EncMode::Turbo)
  {
    errMsg = "Unsupported EncMode";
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

  const bool useRdoq   = (cfg.mode == EncMode::Turbo) ? false : cfg.useRDOQ;
  const bool useRdoqTs = (cfg.mode == EncMode::Turbo) ? false : cfg.useRDOQTS;
  m_impl->trQuant.init(1u << cfg.quadtreeTULog2MaxSize,
                       useRdoq,
                       useRdoqTs,
                       false,
                       cfg.useTransformSkipFast);
  m_impl->trQuant.setUseScalingList(false);
  m_impl->trQuant.setFlatScalingList(m_impl->sps.maxLog2TrDynamicRange, m_impl->sps.bitDepths);

  if (cfg.mode == EncMode::Turbo)
  {
    m_impl->turboEncCu = std::make_unique<TurboEncCu>(m_impl->trQuant, m_impl->turboRateTable, true);
    m_impl->turboRateTableQp = -1;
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
  }
  m_impl->pic.create(m_impl->sps, m_impl->pps);

  if (cfg.useSAO)
  {
    m_impl->sao.create(cfg.sourceWidth, cfg.sourceHeight, CHROMA_420, cfg.maxCUWidth, cfg.maxCUHeight, 0, 0);
    m_impl->sao.createEncData(cfg.saoLcuBoundary);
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
  m_impl->pic.destroy();
  m_impl->encCu.reset();
  m_impl->turboEncCu.reset();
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
  pic.create(m_impl->sps, m_impl->pps);
  copyFrameToOrgPlanes(orgFrame, pic);

  Slice& slice                         = pic.slice(0);
  slice.poc                            = poc;
  slice.lastIDR                        = m_impl->lastIDR;
  slice.sliceIdx                       = 0u;
  slice.sliceQp                        = cfg.qp;
  slice.depth                          = 0;
  slice.sliceType                      = I_SLICE;
  slice.encCABACTableIdx               = I_SLICE;
  slice.nalUnitType                    = nalType;
  slice.tLayer                         = 0u;
  slice.enableTMVPFlag                 = (cfg.tmvpModeId == 1);
  slice.lfCrossSliceBoundaryFlag       = m_impl->pps.loopFilterAcrossSlicesEnabled;
  slice.deblockingFilterOverrideFlag   = m_impl->pps.deblockingFilterControlPresent ? m_impl->pps.deblockingFilterOverrideEnabled : false;
  slice.deblockingFilterDisable        = m_impl->pps.picDisableDeblockingFilter;
  slice.deblockingFilterBetaOffsetDiv2 = m_impl->pps.betaOffsetDiv2;
  slice.deblockingFilterTcOffsetDiv2   = m_impl->pps.tcOffsetDiv2;
  slice.sliceCurStartCtuTsAddr         = 0u;
  slice.sliceCurEndCtuTsAddr           = pic.numCtus;
  slice.sliceSegmentCurStartCtuTsAddr  = 0u;
  slice.sliceSegmentCurEndCtuTsAddr    = pic.numCtus;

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

    slice.lambdas[COMPONENT_Y]  = dLambda;
    slice.lambdas[COMPONENT_Cb] = dLambda / weightCb;
    slice.lambdas[COMPONENT_Cr] = dLambda / weightCr;
    m_impl->trQuant.setLambdas(slice.lambdas);
  }
  else
  {
    if (m_impl->turboRateTableQp != cfg.qp)
    {
      m_impl->turboRateTable.initForIntraQp(cfg.qp);
      m_impl->turboRateTableQp = cfg.qp;
    }
  }

  CtuCompressor* compressor = (cfg.mode == EncMode::Turbo)
                                ? static_cast<CtuCompressor*>(m_impl->turboEncCu.get())
                                : static_cast<CtuCompressor*>(m_impl->encCu.get());
  assert(compressor != nullptr);
  m_impl->encSlice.compressSlice(pic, 0u, *compressor, m_impl->cabacRd);
  if (cfg.useSAO && cfg.saoLcuBoundary)
  {
    m_impl->encGop.runPreDbfSaoStats(pic, m_impl->sao);
  }

  Bool sliceSaoEnabled[MAX_NUM_COMPONENT] = { false, false, false };
  if (cfg.mode == EncMode::Turbo)
  {
    m_impl->encGop.runInLoopFiltersTurbo(pic,
                                         m_impl->sao,
                                         cfg.useSAO,
                                         cfg.saoLcuBoundary,
                                         cfg.testSAODisableAtPictureLevel,
                                         m_impl->turboRateTable,
                                         sliceSaoEnabled);
  }
  else
  {
    m_impl->encGop.runInLoopFilters(pic,
                                    m_impl->sao,
                                    cfg.useSAO,
                                    cfg.saoLcuBoundary,
                                    cfg.testSAODisableAtPictureLevel,
                                    cfg.saoEncodingRate,
                                    cfg.saoEncodingRateChroma,
                                    sliceSaoEnabled);
  }

  const bool writePS = (poc == 0) || (cfg.reWriteParamSetsFlag && slice.isIRAP());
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

  OutputBitstream substream;
  UInt            numBinsCoded = 0u;
  m_impl->encGop.encodeSliceBitstream(pic, 0u, m_impl->encSlice, m_impl->binEncoder, &substream, numBinsCoded);

  OutputBitstream sliceBs;
  VLCWriter       vlc(&sliceBs);
  vlc.codeSliceHeader(slice);
  vlc.writeByteAlignment();
  sliceBs.appendBytes(substream.getFIFO().data(), substream.getByteStreamLength());

  NalUnitPacket     slicePkt           = writeNaluContent(slice.nalUnitType, sliceBs.getByteStream(), slice.tLayer, 0u);
  const std::size_t bytesBeforePadding = slicePkt.nalUnitData.size();
  applyCabacZeroWordPadding(
    slice.sps, numBinsCoded, bytesBeforePadding, slicePkt.nalUnitData, cfg.cabacZeroWordPaddingEnabled);
  outAccessUnit.push_back(std::move(slicePkt));

  copyRecPlanesToOutput(pic, outRecPic);

  if (outStats != nullptr)
  {
    UInt64 totalBits = 0u;
    for (const auto& pkt : outAccessUnit)
    {
      totalBits += static_cast<UInt64>(pkt.nalUnitData.size()) * 8u;
    }
    outStats->poc         = poc;
    outStats->nalUnitType = slice.nalUnitType;
    outStats->qp          = slice.sliceQp;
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
