/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_NALWRITER_H
#define EDABK_HEVC_ENCODERLIB_NALWRITER_H

#include "CommonLib/CommonDef.h"
#include "CommonLib/Slice.h"

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <vector>

struct NalUnitPacket
{
  NalUnitType          type       = NAL_UNIT_CODED_SLICE_TRAIL_R;
  UInt                 temporalId = 0;
  UInt                 layerId    = 0;
  std::vector<uint8_t> nalUnitData;
};

NalUnitPacket writeNaluContent(NalUnitType                 type,
                               const std::vector<uint8_t>& rbsp,
                               UInt                        temporalId = 0,
                               UInt                        layerId    = 0);

void applyCabacZeroWordPadding(const SequenceParams& sps,
                               std::size_t           binCountsInNalUnits,
                               std::size_t           numBytesInVclNalUnits,
                               std::vector<uint8_t>& nalUnitData,
                               bool                  enabled = true);

std::vector<UInt> writeAnnexB(std::ostream& out, const std::vector<NalUnitPacket>& accessUnit);

#endif
