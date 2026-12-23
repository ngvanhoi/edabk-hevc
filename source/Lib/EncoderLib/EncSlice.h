/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_ENCSLICE_H
#define EDABK_HEVC_ENCODERLIB_ENCSLICE_H

#include "BinEncoder.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/Contexts.h"

struct SAOBlkParam;
class OutputBitstream;
class Picture;
class Slice;

class EncCu;

class EncSlice
{
public:
  void compressSlice(Picture& pic, size_t sliceIdx, EncCu& encCu, CabacRdState& cabacRd);

  void countCtuBits(const Picture& pic, UInt ctuRsAddr, const Slice& slice, BinEncIf& coder) const;

  void beginSliceEncode(Picture& pic, size_t sliceIdx, BinEncoder& binEncoder);

  void encodeSingleCtu(Picture&           pic,
                       Slice&             slice,
                       UInt               ctuTsAddr,
                       const SAOBlkParam* curSaoParam,
                       BinEncoder&        binEncoder,
                       OutputBitstream*   substreams);

  void finishSliceEncode(Slice& slice, BinEncoder& binEncoder, UInt& numBinsCoded);

  void encodeSlice(Picture&         pic,
                   size_t           sliceIdx,
                   BinEncoder&      binEncoder,
                   OutputBitstream* substreams,
                   UInt&            numBinsCoded);

private:
  Ctx m_lastSliceSegmentEndCtx;
  Ctx m_entropySyncCtx;
};

#endif
