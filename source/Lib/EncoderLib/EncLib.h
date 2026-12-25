/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_ENCLIB_H
#define EDABK_HEVC_ENCODERLIB_ENCLIB_H

#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Picture.h"
#include "NALWriter.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

enum class EncMode : uint8_t
{
  Exact = 0,
  Fast  = 1,
};

enum class FastRmdMode : uint8_t
{
  Full35     = 0,
  Gradient10 = 1,
};

struct EncCfg
{
  Int         sourceWidth                  = 0;
  Int         sourceHeight                 = 0;
  Int         confWinLeft                  = 0;
  Int         confWinRight                 = 0;
  Int         confWinTop                   = 0;
  Int         confWinBottom                = 0;
  Int         frameRate                    = 30;
  Int         framesToBeEncoded            = 1;
  Int         qp                           = 32;
  Int         intraPeriod                  = 1;
  Int         decodingRefreshType          = 1;
  Int         gopSize                      = 1;
  bool        reWriteParamSetsFlag         = true;
  UInt        maxCUWidth                   = 64;
  UInt        maxCUHeight                  = 64;
  UInt        maxPartitionDepth            = 4;
  UInt        quadtreeTULog2MaxSize        = 5;
  UInt        quadtreeTULog2MinSize        = 2;
  UInt        quadtreeTUMaxDepthIntra      = 3;
  UInt        quadtreeTUMaxDepthInter      = 3;
  bool        useAMP                       = true;
  bool        useSAO                       = true;
  bool        saoLcuBoundary               = false;
  bool        testSAODisableAtPictureLevel = false;
  Double      saoEncodingRate              = 0.75;
  Double      saoEncodingRateChroma        = 0.5;
  bool        useRDOQ                      = true;
  bool        useRDOQTS                    = true;
  bool        useTransformSkip             = true;
  bool        useTransformSkipFast         = true;
  UInt        log2MaxTransformSkipBlockSize = 2;
  bool        useSignDataHiding            = true;
  bool        useStrongIntraSmoothing      = true;
  bool        fastUDIUseMPM                = true;
  Int         tmvpModeId                   = 1;
  bool        loopFilterDisable            = false;
  bool        loopFilterOffsetInPPS        = true;
  Int         loopFilterBetaOffsetDiv2     = 0;
  Int         loopFilterTcOffsetDiv2       = 0;
  bool        lfCrossSliceBoundaryFlag     = true;
  bool        lfCrossTileBoundaryFlag      = true;
  Int         internalBitDepth             = 8;
  bool               cabacZeroWordPaddingEnabled  = true;
  Int                sliceMode                    = 0;
  Int                sliceArgument                = 0;
  bool               tileUniformSpacing           = false;
  Int                numTileColumnsMinus1         = 0;
  Int                numTileRowsMinus1            = 0;
  std::vector<UInt>  tileColumnWidthArray;
  std::vector<UInt>  tileRowHeightArray;
  bool               waveFrontSynchro             = false;
  std::string        profile                      = "main";
  std::string level                        = "none";
  EncMode       mode                         = EncMode::Exact;
  FastRmdMode   fastRmdMode                  = FastRmdMode::Gradient10;
  FastQuantMode fastQuantMode                = FastQuantMode::DirectParallelRdoq;
};

struct EncFrameStats
{
  Int         poc         = 0;
  NalUnitType nalUnitType = NAL_UNIT_CODED_SLICE_IDR_W_RADL;
  Int         qp          = 0;
  UInt64      bits        = 0;
};

bool validateEncCfg(const EncCfg& cfg, std::string& errMsg);

class EncLib
{
public:
  EncLib();
  ~EncLib();

  EncLib(const EncLib&)            = delete;
  EncLib& operator=(const EncLib&) = delete;

  bool init(const EncCfg& cfg, std::string* errMsg = nullptr);
  void destroy();

  void encodePicture(Int                                             poc,
                     const std::array<CPelBuf, MAX_NUM_COMPONENT>&   orgFrame,
                     std::vector<NalUnitPacket>&                     outAccessUnit,
                     Picture&                                        outRecPic,
                     EncFrameStats*                                  outStats = nullptr);

  const VPSParams&      vps() const;
  const SequenceParams& sps() const;
  const PictureParams&  pps() const;

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

#endif
