/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_ENCGOP_H
#define EDABK_HEVC_ENCODERLIB_ENCGOP_H

#include "CommonLib/CommonDef.h"

class BinEncoder;
class EncSampleAdaptiveOffset;
class EncSlice;
class OutputBitstream;
class Picture;
struct StaticRateTable;

class EncGOP
{
public:
  void runPreDbfSaoStats(const Picture& pic, EncSampleAdaptiveOffset& sao) const;

  void runSaoFilter(Picture&                 pic,
                    EncSampleAdaptiveOffset& sao,
                    bool                     saoCtuBoundary,
                    bool                     testSAODisableAtPictureLevel,
                    Double                   saoEncodingRate,
                    Double                   saoEncodingRateChroma,
                    Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const;

  void runInLoopFilters(Picture&                 pic,
                        EncSampleAdaptiveOffset& sao,
                        bool                     useSAO,
                        bool                     saoCtuBoundary,
                        bool                     testSAODisableAtPictureLevel,
                        Double                   saoEncodingRate,
                        Double                   saoEncodingRateChroma,
                        Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const;

  void runInLoopFiltersFixedPoint(Picture&                 pic,
                            EncSampleAdaptiveOffset& sao,
                            bool                     useSAO,
                            bool                     saoCtuBoundary,
                            bool                     testSAODisableAtPictureLevel,
                            const StaticRateTable&   rateTable,
                            Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const;

  void encodeSliceBitstream(Picture&         pic,
                            size_t           sliceIdx,
                            EncSlice&        encSlice,
                            BinEncoder&      binEncoder,
                            OutputBitstream* substreams,
                            UInt&            numBinsCoded) const;
};

#endif
