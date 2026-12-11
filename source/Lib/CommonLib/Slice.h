/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_SLICE_H
#define EDABK_HEVC_COMMONLIB_SLICE_H

#include "CommonDef.h"
#include "ParameterSets.h"

#include <vector>

class Slice
{
public:
  SequenceParams    sps;
  PictureParams     pps;
  Int               poc                            = 0;
  Int               lastIDR                        = 0;
  UInt              sliceIdx                       = 0;
  Int               sliceQp                        = 26;
  Int               depth                          = 0;
  SliceType         sliceType                      = I_SLICE;
  SliceType         encCABACTableIdx               = I_SLICE;
  NalUnitType       nalUnitType                    = NAL_UNIT_CODED_SLICE_IDR_W_RADL;
  UInt              tLayer                         = 0;
  bool              enableTMVPFlag                 = true;
  UInt              sliceCurStartCtuTsAddr         = 0;
  UInt              sliceCurEndCtuTsAddr           = 0;
  UInt              sliceSegmentCurStartCtuTsAddr  = 0;
  UInt              sliceSegmentCurStartCtuRsAddr  = 0;
  UInt              sliceSegmentCurEndCtuTsAddr    = 0;
  bool              dependentSliceSegmentFlag      = false;
  bool              deblockingFilterOverrideFlag   = false;
  bool              deblockingFilterDisable        = false;
  Int               deblockingFilterBetaOffsetDiv2 = 0;
  Int               deblockingFilterTcOffsetDiv2   = 0;
  bool              lfCrossSliceBoundaryFlag       = true;
  bool              saoEnabledFlag[MAX_NUM_CHANNEL_TYPE] = { false, false };
  Double            lambdas[MAX_NUM_COMPONENT]     = { 0.0, 0.0, 0.0 };
  std::vector<UInt> substreamSizes;

  bool isIntra() const { return sliceType == I_SLICE; }
  bool isIRAP() const { return (nalUnitType >= 16) && (nalUnitType <= 23); }
  bool isIDR() const
  {
    return nalUnitType == NAL_UNIT_CODED_SLICE_IDR_W_RADL ||
           nalUnitType == NAL_UNIT_CODED_SLICE_IDR_N_LP;
  }

  bool getSaoEnabledFlag(ChannelType ch) const { return saoEnabledFlag[ch]; }
  void setSaoEnabledFlag(ChannelType ch, bool enabled) { saoEnabledFlag[ch] = enabled; }

  void addSubstreamSize(UInt size) { substreamSizes.push_back(size); }
};

#endif
