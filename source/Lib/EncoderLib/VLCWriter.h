/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_VLCWRITER_H
#define EDABK_HEVC_ENCODERLIB_VLCWRITER_H

#include "CommonLib/BitStream.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/Slice.h"

class VLCWriter
{
public:
  explicit VLCWriter(OutputBitstream* bitIf = nullptr) : m_bitIf(bitIf) {}

  void writeCode(UInt code, UInt length);
  void writeFlag(UInt flag);
  void writeUvlc(UInt code);
  void writeSvlc(Int code);
  void writeRbspTrailingBits();
  void writeByteAlignment();

  void codeProfileTier(const ProfileTierLevelParams& ptl);
  void codePTL(const ProfileTierLevelParams& ptl, bool profilePresentFlag, Int maxNumSubLayersMinus1);
  void codeVPS(const VPSParams& vps);
  void codeSPS(const SequenceParams& sps);
  void codePPS(const PictureParams& pps);
  void codeSliceHeader(const Slice& slice);
  void codeTilesWPPEntryPoint(const Slice& slice);

private:
  OutputBitstream* m_bitIf = nullptr;
};

#endif
