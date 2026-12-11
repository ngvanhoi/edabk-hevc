/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncGOP.h"

#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/Picture.h"
#include "EncSampleAdaptiveOffset.h"
#include "EncSlice.h"

#include <cassert>

void EncGOP::runPreDbfSaoStats(const Picture& pic, EncSampleAdaptiveOffset& sao) const
{
  sao.getPreDBFStatistics(pic);
}

void EncGOP::runSaoFilter(Picture&                 pic,
                          EncSampleAdaptiveOffset& sao,
                          bool                     saoCtuBoundary,
                          bool                     testSAODisableAtPictureLevel,
                          Double                   saoEncodingRate,
                          Double                   saoEncodingRateChroma,
                          Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const
{
  sao.initRDOCabacCoder(pic.slice(0));
  sao.processPicture(pic,
                     sliceEnabled,
                     pic.slice(0).lambdas,
                     testSAODisableAtPictureLevel,
                     saoEncodingRate,
                     saoEncodingRateChroma,
                     saoCtuBoundary);

  assert(sliceEnabled[COMPONENT_Cb] == sliceEnabled[COMPONENT_Cr]);
  for (Slice& s : pic.slices)
  {
    s.setSaoEnabledFlag(CHANNEL_TYPE_LUMA, sliceEnabled[COMPONENT_Y] != 0);
    s.setSaoEnabledFlag(CHANNEL_TYPE_CHROMA, sliceEnabled[COMPONENT_Cb] != 0);
  }
}

void EncGOP::runInLoopFilters(Picture&                 pic,
                              EncSampleAdaptiveOffset& sao,
                              bool                     useSAO,
                              bool                     saoCtuBoundary,
                              bool                     testSAODisableAtPictureLevel,
                              Double                   saoEncodingRate,
                              Double                   saoEncodingRateChroma,
                              Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const
{
  deblockIntraPicture(pic);
  if (useSAO)
  {
    runSaoFilter(pic,
                 sao,
                 saoCtuBoundary,
                 testSAODisableAtPictureLevel,
                 saoEncodingRate,
                 saoEncodingRateChroma,
                 sliceEnabled);
  }
}

void EncGOP::runInLoopFiltersTurbo(Picture&                 pic,
                                   EncSampleAdaptiveOffset& sao,
                                   bool                     useSAO,
                                   bool                     saoCtuBoundary,
                                   bool                     testSAODisableAtPictureLevel,
                                   const TurboRateTable&    rateTable,
                                   Bool                     sliceEnabled[MAX_NUM_COMPONENT]) const
{
  deblockIntraPicture(pic);
  if (useSAO)
  {
    sao.processPictureTurbo(pic,
                            sliceEnabled,
                            rateTable,
                            testSAODisableAtPictureLevel,
                            saoCtuBoundary);
    assert(sliceEnabled[COMPONENT_Cb] == sliceEnabled[COMPONENT_Cr]);
    for (Slice& s : pic.slices)
    {
      s.setSaoEnabledFlag(CHANNEL_TYPE_LUMA, sliceEnabled[COMPONENT_Y] != 0);
      s.setSaoEnabledFlag(CHANNEL_TYPE_CHROMA, sliceEnabled[COMPONENT_Cb] != 0);
    }
  }
}

void EncGOP::encodeSliceBitstream(Picture&         pic,
                                  size_t           sliceIdx,
                                  EncSlice&        encSlice,
                                  BinEncoder&      binEncoder,
                                  OutputBitstream* substreams,
                                  UInt&            numBinsCoded) const
{
  encSlice.encodeSlice(pic, sliceIdx, binEncoder, substreams, numBinsCoded);
}
