/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_PARAMETERSETS_H
#define EDABK_HEVC_COMMONLIB_PARAMETERSETS_H

#include "CommonDef.h"

#include <array>
#include <vector>

struct ProfileTierLevelParams
{
  UInt                 profileSpace            = 0;
  Level::Tier          tierFlag                = Level::MAIN;
  Profile::Name        profileIdc              = Profile::MAIN;
  std::array<bool, 32> profileCompatibilityFlag = []() {
    std::array<bool, 32> flags{};
    flags[Profile::MAIN]   = true;
    flags[Profile::MAIN10] = true;
    return flags;
  }();
  Level::Name          levelIdc                = Level::NONE;
  bool                 progressiveSourceFlag   = false;
  bool                 interlacedSourceFlag    = false;
  bool                 nonPackedConstraintFlag = false;
  bool                 frameOnlyConstraintFlag = false;
};

struct VPSParams
{
  UInt                   vpsId                   = 0;
  UInt                   maxTLayers              = 1;
  bool                   temporalIdNestingFlag   = true;
  ProfileTierLevelParams ptl;
  UInt                   maxDecPicBuffering      = 1;
  UInt                   numReorderPics          = 0;
  UInt                   maxLatencyIncreasePlus1 = 0;
};

struct SequenceParams
{
  UInt                   spsId                         = 0;
  UInt                   vpsId                         = 0;
  ProfileTierLevelParams ptl;
  Int                    picWidth                      = 0;
  Int                    picHeight                     = 0;
  Int                    confWinLeft                   = 0;
  Int                    confWinRight                  = 0;
  Int                    confWinTop                    = 0;
  Int                    confWinBottom                 = 0;
  ChromaFormat           chromaFormat                  = CHROMA_420;
  BitDepths              bitDepths;
  UInt                   bitsForPOC                    = 8;
  UInt                   maxTLayers                    = 1;
  bool                   temporalIdNestingFlag         = true;
  UInt                   maxDecPicBuffering            = 1;
  UInt                   numReorderPics                = 0;
  UInt                   maxLatencyIncreasePlus1       = 0;
  UInt                   ctuWidth                      = 64;
  UInt                   ctuHeight                     = 64;
  UInt                   maxTotalCUDepth               = 4;
  UInt                   log2DiffMaxMinCodingBlockSize = 3;
  UInt                   quadtreeTULog2MinSize         = 2;
  UInt                   quadtreeTULog2MaxSize         = 5;
  UInt                   quadtreeTUMaxDepthInter       = 3;
  UInt                   quadtreeTUMaxDepthIntra       = 3;
  bool                   useAMP                        = true;
  UInt                   numShortTermRefPicSets        = 2;
  bool                   spsTemporalMVPEnabled         = true;
  bool                   useSAO                        = true;
  bool                   useStrongIntraSmoothing       = true;
  bool                   intraSmoothingDisabled        = false;
  bool                   usePCM                        = false;
  bool                   pcmFilterDisable              = false;
  bool                   scalingListEnabled            = false;
  bool                   transformSkipRotation         = false;
  bool                   transformSkipContext          = false;
  bool                   extendedPrecision             = false;
  bool                   cabacBypassAlignment          = false;
  bool                   persistentRiceAdaptation      = false;
  Int                    maxLog2TrDynamicRange[MAX_NUM_CHANNEL_TYPE] = { 15, 15 };
  Int                    qpBDOffset[MAX_NUM_CHANNEL_TYPE]            = { 0, 0 };
};

struct PictureParams
{
  UInt ppsId                           = 0;
  UInt spsId                           = 0;
  UInt numRefIdxL0DefaultActive        = 4;
  UInt numRefIdxL1DefaultActive        = 4;
  Int  picInitQPMinus26                = 0;
  bool sliceChromaQpFlag               = false;
  bool constrainedIntraPred            = false;
  bool signDataHidingEnabled           = true;
  bool useTransformSkip                = true;
  UInt log2MaxTransformSkipBlockSize   = 2;
  bool useDQP                          = false;
  bool transquantBypassEnabled         = false;
  bool cabacInitPresent                = true;
  bool loopFilterAcrossTilesEnabled    = true;
  bool loopFilterAcrossSlicesEnabled   = true;
  bool dependentSliceSegmentsEnabled   = false;
  bool              entropyCodingSyncEnabled        = false;
  bool              tileUniformSpacing              = false;
  Int               numTileColumnsMinus1            = 0;
  Int               numTileRowsMinus1               = 0;
  std::vector<UInt> tileColumnWidths;
  std::vector<UInt> tileRowHeights;
  bool deblockingFilterControlPresent  = false;
  bool deblockingFilterOverrideEnabled = false;
  bool picDisableDeblockingFilter      = false;
  Int  betaOffsetDiv2                  = 0;
  Int  tcOffsetDiv2                    = 0;
  Int  chromaQpOffset[MAX_NUM_COMPONENT] = { 0, 0, 0 };
};

#endif
