/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "VLCWriter.h"

#include <cassert>

namespace
{
inline UInt log2Unsigned(UInt value)
{
  UInt log2Val = 0;
  while (value > 1u)
  {
    value >>= 1u;
    ++log2Val;
  }
  return log2Val;
}

inline Int winUnitX(ChromaFormat fmt)
{
  return (fmt == CHROMA_420 || fmt == CHROMA_422) ? 2 : 1;
}

inline Int winUnitY(ChromaFormat fmt)
{
  return (fmt == CHROMA_420) ? 2 : 1;
}
} // namespace

void VLCWriter::writeCode(UInt code, UInt length)
{
  assert(m_bitIf != nullptr);
  assert(length > 0u);
  m_bitIf->write(code, length);
}

void VLCWriter::writeFlag(UInt flag)
{
  assert(m_bitIf != nullptr);
  m_bitIf->write(flag != 0u ? 1u : 0u, 1u);
}

void VLCWriter::writeUvlc(UInt code)
{
  UInt length = 1u;
  UInt temp   = ++code;
  assert(temp != 0u);
  while (temp != 1u)
  {
    temp >>= 1u;
    length += 2u;
  }
  m_bitIf->write(0u, length >> 1u);
  m_bitIf->write(code, (length + 1u) >> 1u);
}

void VLCWriter::writeSvlc(Int code)
{
  const UInt uval = (code <= 0) ? (static_cast<UInt>(-code) << 1u) : ((static_cast<UInt>(code) << 1u) - 1u);
  writeUvlc(uval);
}

void VLCWriter::writeRbspTrailingBits()
{
  writeFlag(1u);
  while (m_bitIf->getNumBitsUntilByteAligned() != 0u)
  {
    writeFlag(0u);
  }
}

void VLCWriter::writeByteAlignment()
{
  m_bitIf->writeByteAlignment();
}

void VLCWriter::codeProfileTier(const ProfileTierLevelParams& ptl)
{
  writeCode(ptl.profileSpace, 2u);
  writeFlag(ptl.tierFlag == Level::HIGH ? 1u : 0u);
  writeCode(static_cast<UInt>(ptl.profileIdc), 5u);
  for (Int j = 0; j < 32; ++j)
  {
    writeFlag(ptl.profileCompatibilityFlag[j] ? 1u : 0u);
  }
  writeFlag(ptl.progressiveSourceFlag ? 1u : 0u);
  writeFlag(ptl.interlacedSourceFlag ? 1u : 0u);
  writeFlag(ptl.nonPackedConstraintFlag ? 1u : 0u);
  writeFlag(ptl.frameOnlyConstraintFlag ? 1u : 0u);

  if (ptl.profileIdc == Profile::MAIN10)
  {
    writeCode(0u, 7u);
    writeFlag(0u);
    writeCode(0u, 16u);
    writeCode(0u, 16u);
    writeCode(0u, 3u);
  }
  else
  {
    writeCode(0u, 16u);
    writeCode(0u, 16u);
    writeCode(0u, 11u);
  }
  writeFlag(0u); // inbld_flag
}

void VLCWriter::codePTL(const ProfileTierLevelParams& ptl, bool profilePresentFlag, Int maxNumSubLayersMinus1)
{
  if (profilePresentFlag)
  {
    codeProfileTier(ptl);
  }
  writeCode(static_cast<UInt>(ptl.levelIdc), 8u);
  for (Int i = 0; i < maxNumSubLayersMinus1; ++i)
  {
    writeFlag(0u);
    writeFlag(0u);
  }
  if (maxNumSubLayersMinus1 > 0)
  {
    for (Int i = maxNumSubLayersMinus1; i < 8; ++i)
    {
      writeCode(0u, 2u);
    }
  }
}

void VLCWriter::codeVPS(const VPSParams& vps)
{
  assert(vps.maxTLayers > 0u);
  writeCode(vps.vpsId, 4u);
  writeFlag(1u); // vps_base_layer_internal_flag
  writeFlag(1u); // vps_base_layer_available_flag
  writeCode(0u, 6u); // vps_max_layers_minus1
  writeCode(vps.maxTLayers - 1u, 3u);
  writeFlag(vps.temporalIdNestingFlag ? 1u : 0u);
  assert(vps.maxTLayers > 1u || vps.temporalIdNestingFlag);
  writeCode(0xffffu, 16u);
  codePTL(vps.ptl, true, static_cast<Int>(vps.maxTLayers) - 1);

  writeFlag(1u); // vps_sub_layer_ordering_info_present_flag
  for (UInt i = 0; i <= vps.maxTLayers - 1u; ++i)
  {
    assert(vps.maxDecPicBuffering >= 1u);
    writeUvlc(vps.maxDecPicBuffering - 1u);
    writeUvlc(vps.numReorderPics);
    writeUvlc(vps.maxLatencyIncreasePlus1);
  }

  writeCode(0u, 6u); // vps_max_layer_id
  writeUvlc(0u);     // vps_num_layer_sets_minus1 (maxOpSets - 1 = 0)
  writeFlag(0u);     // vps_timing_info_present_flag
  writeFlag(0u);     // vps_extension_flag
  writeRbspTrailingBits();
}

void VLCWriter::codeSPS(const SequenceParams& sps)
{
  assert(sps.maxTLayers > 0u);
  assert(sps.ctuWidth == sps.ctuHeight);

  const bool chromaEnabled = (sps.chromaFormat != CHROMA_400);

  writeCode(sps.vpsId, 4u);
  writeCode(sps.maxTLayers - 1u, 3u);
  writeFlag(sps.temporalIdNestingFlag ? 1u : 0u);
  codePTL(sps.ptl, true, static_cast<Int>(sps.maxTLayers) - 1);
  writeUvlc(sps.spsId);
  writeUvlc(static_cast<UInt>(sps.chromaFormat));
  if (sps.chromaFormat == CHROMA_444)
  {
    writeFlag(0u); // separate_colour_plane_flag
  }
  writeUvlc(static_cast<UInt>(sps.picWidth));
  writeUvlc(static_cast<UInt>(sps.picHeight));

  const bool confEnabled =
    (sps.confWinLeft != 0 || sps.confWinRight != 0 || sps.confWinTop != 0 || sps.confWinBottom != 0);
  writeFlag(confEnabled ? 1u : 0u);
  if (confEnabled)
  {
    writeUvlc(static_cast<UInt>(sps.confWinLeft / winUnitX(sps.chromaFormat)));
    writeUvlc(static_cast<UInt>(sps.confWinRight / winUnitX(sps.chromaFormat)));
    writeUvlc(static_cast<UInt>(sps.confWinTop / winUnitY(sps.chromaFormat)));
    writeUvlc(static_cast<UInt>(sps.confWinBottom / winUnitY(sps.chromaFormat)));
  }

  writeUvlc(static_cast<UInt>(sps.bitDepths.recon[CHANNEL_TYPE_LUMA] - 8));
  writeUvlc(static_cast<UInt>(sps.bitDepths.recon[CHANNEL_TYPE_CHROMA] - 8));
  assert(sps.bitsForPOC >= 4u);
  writeUvlc(sps.bitsForPOC - 4u);

  writeFlag(1u); // sps_sub_layer_ordering_info_present_flag
  for (UInt i = 0; i <= sps.maxTLayers - 1u; ++i)
  {
    assert(sps.maxDecPicBuffering >= 1u);
    writeUvlc(sps.maxDecPicBuffering - 1u);
    writeUvlc(sps.numReorderPics);
    writeUvlc(sps.maxLatencyIncreasePlus1);
  }

  const UInt minCuSize     = sps.ctuWidth >> sps.log2DiffMaxMinCodingBlockSize;
  const UInt log2MinCuSize = log2Unsigned(minCuSize);
  assert(log2MinCuSize >= 3u);
  writeUvlc(log2MinCuSize - 3u);
  writeUvlc(sps.log2DiffMaxMinCodingBlockSize);
  writeUvlc(sps.quadtreeTULog2MinSize - 2u);
  writeUvlc(sps.quadtreeTULog2MaxSize - sps.quadtreeTULog2MinSize);
  writeUvlc(sps.quadtreeTUMaxDepthInter - 1u);
  writeUvlc(sps.quadtreeTUMaxDepthIntra - 1u);

  writeFlag(sps.scalingListEnabled ? 1u : 0u);
  if (sps.scalingListEnabled)
  {
    writeFlag(0u); // sps_scaling_list_data_present_flag
  }

  writeFlag(sps.useAMP ? 1u : 0u);
  writeFlag(sps.useSAO ? 1u : 0u);
  writeFlag(sps.usePCM ? 1u : 0u);
  if (sps.usePCM)
  {
    writeCode(7u, 4u);
    writeCode(chromaEnabled ? 7u : 0u, 4u);
    writeUvlc(0u);
    writeUvlc(2u);
    writeFlag(sps.pcmFilterDisable ? 1u : 0u);
  }

  writeUvlc(sps.numShortTermRefPicSets);
  for (UInt i = 0; i < sps.numShortTermRefPicSets; ++i)
  {
    if (i > 0u)
    {
      writeFlag(0u); // inter_ref_pic_set_prediction_flag = 0
    }
    writeUvlc(0u); // num_negative_pics
    writeUvlc(0u); // num_positive_pics
  }

  writeFlag(0u); // long_term_ref_pics_present_flag
  writeFlag(sps.spsTemporalMVPEnabled ? 1u : 0u);
  writeFlag(sps.useStrongIntraSmoothing ? 1u : 0u);
  writeFlag(0u); // vui_parameters_present_flag
  writeFlag(0u); // sps_extension_present_flag
  writeRbspTrailingBits();
}

void VLCWriter::codePPS(const PictureParams& pps)
{
  writeUvlc(pps.ppsId);
  writeUvlc(pps.spsId);
  writeFlag(pps.dependentSliceSegmentsEnabled ? 1u : 0u);
  writeFlag(0u); // output_flag_present_flag
  writeCode(0u, 3u); // num_extra_slice_header_bits
  writeFlag(pps.signDataHidingEnabled ? 1u : 0u);
  writeFlag(pps.cabacInitPresent ? 1u : 0u);
  assert(pps.numRefIdxL0DefaultActive >= 1u && pps.numRefIdxL1DefaultActive >= 1u);
  writeUvlc(pps.numRefIdxL0DefaultActive - 1u);
  writeUvlc(pps.numRefIdxL1DefaultActive - 1u);
  writeSvlc(pps.picInitQPMinus26);
  writeFlag(pps.constrainedIntraPred ? 1u : 0u);
  writeFlag(pps.useTransformSkip ? 1u : 0u);
  writeFlag(pps.useDQP ? 1u : 0u);
  if (pps.useDQP)
  {
    writeUvlc(0u); // diff_cu_qp_delta_depth
  }
  writeSvlc(pps.chromaQpOffset[COMPONENT_Cb]);
  writeSvlc(pps.chromaQpOffset[COMPONENT_Cr]);
  writeFlag(pps.sliceChromaQpFlag ? 1u : 0u);
  writeFlag(0u); // weighted_pred_flag
  writeFlag(0u); // weighted_bipred_flag
  writeFlag(pps.transquantBypassEnabled ? 1u : 0u);
  const bool tilesEnabled = (pps.numTileColumnsMinus1 > 0 || pps.numTileRowsMinus1 > 0);
  writeFlag(tilesEnabled ? 1u : 0u);
  writeFlag(pps.entropyCodingSyncEnabled ? 1u : 0u);
  if (tilesEnabled)
  {
    writeUvlc(static_cast<UInt>(pps.numTileColumnsMinus1));
    writeUvlc(static_cast<UInt>(pps.numTileRowsMinus1));
    writeFlag(pps.tileUniformSpacing ? 1u : 0u); // uniform_spacing_flag
    if (!pps.tileUniformSpacing)
    {
      for (Int i = 0; i < pps.numTileColumnsMinus1; ++i)
      {
        assert(static_cast<size_t>(i) < pps.tileColumnWidths.size());
        assert(pps.tileColumnWidths[static_cast<size_t>(i)] >= 1u);
        writeUvlc(pps.tileColumnWidths[static_cast<size_t>(i)] - 1u);
      }
      for (Int i = 0; i < pps.numTileRowsMinus1; ++i)
      {
        assert(static_cast<size_t>(i) < pps.tileRowHeights.size());
        assert(pps.tileRowHeights[static_cast<size_t>(i)] >= 1u);
        writeUvlc(pps.tileRowHeights[static_cast<size_t>(i)] - 1u);
      }
    }
    writeFlag(pps.loopFilterAcrossTilesEnabled ? 1u : 0u);
  }
  writeFlag(pps.loopFilterAcrossSlicesEnabled ? 1u : 0u);
  writeFlag(pps.deblockingFilterControlPresent ? 1u : 0u);
  if (pps.deblockingFilterControlPresent)
  {
    writeFlag(pps.deblockingFilterOverrideEnabled ? 1u : 0u);
    writeFlag(pps.picDisableDeblockingFilter ? 1u : 0u);
    if (!pps.picDisableDeblockingFilter)
    {
      writeSvlc(pps.betaOffsetDiv2);
      writeSvlc(pps.tcOffsetDiv2);
    }
  }
  writeFlag(0u); // pps_scaling_list_data_present_flag
  writeFlag(0u); // lists_modification_present_flag
  writeUvlc(0u); // log2_parallel_merge_level_minus2
  writeFlag(0u); // slice_segment_header_extension_present_flag

  // Range extension flag needed only if transform_skip is enabled AND log2MaxTransformSkipBlockSize != 2
  const bool ppsRext = pps.useTransformSkip && (pps.log2MaxTransformSkipBlockSize != 2u);
  writeFlag(ppsRext ? 1u : 0u);
  if (ppsRext)
  {
    for (Int i = 0; i < NUM_PPS_EXTENSION_FLAGS; ++i)
    {
      writeFlag(i == PPS_EXT__REXT ? 1u : 0u);
    }
    writeUvlc(pps.log2MaxTransformSkipBlockSize - 2u);
    writeFlag(0u); // cross_component_prediction_enabled_flag
    writeFlag(0u); // chroma_qp_offset_list_enabled_flag
    writeUvlc(0u); // log2_sao_offset_scale_luma
    writeUvlc(0u); // log2_sao_offset_scale_chroma
  }
  writeRbspTrailingBits();
}

void VLCWriter::codeSliceHeader(const Slice& slice)
{
  const SequenceParams& sps           = slice.sps;
  const PictureParams&  pps           = slice.pps;
  const bool            chromaEnabled = (sps.chromaFormat != CHROMA_400);

  const Int  minCuSize      = static_cast<Int>(sps.ctuWidth >> sps.log2DiffMaxMinCodingBlockSize);
  const Int  widthInCtus    = (sps.picWidth + static_cast<Int>(sps.ctuWidth) - 1) / static_cast<Int>(sps.ctuWidth);
  const Int  heightInCtus   = (sps.picHeight + static_cast<Int>(sps.ctuHeight) - 1) / static_cast<Int>(sps.ctuHeight);
  (void)minCuSize;
  const Int  maxSliceSegAddr = widthInCtus * heightInCtus;
  UInt       bitsSliceAddr   = 0u;
  while (maxSliceSegAddr > (1 << bitsSliceAddr))
  {
    ++bitsSliceAddr;
  }

  const UInt sliceSegmentRsAddress = slice.sliceSegmentCurStartCtuRsAddr;
  writeFlag(sliceSegmentRsAddress == 0u ? 1u : 0u); // first_slice_segment_in_pic_flag
  if (slice.isIRAP())
  {
    writeFlag(0u); // no_output_of_prior_pics_flag
  }
  writeUvlc(pps.ppsId);
  if (pps.dependentSliceSegmentsEnabled && sliceSegmentRsAddress != 0u)
  {
    writeFlag(slice.dependentSliceSegmentFlag ? 1u : 0u);
  }
  if (sliceSegmentRsAddress > 0u)
  {
    writeCode(sliceSegmentRsAddress, bitsSliceAddr);
  }

  if (!slice.dependentSliceSegmentFlag)
  {
    writeUvlc(static_cast<UInt>(slice.sliceType));

    if (!slice.isIDR())
    {
      const Int pocLsbMask = (1 << sps.bitsForPOC) - 1;
      const Int pocLsb     = (slice.poc - slice.lastIDR + (1 << sps.bitsForPOC)) & pocLsbMask;
      writeCode(static_cast<UInt>(pocLsb), sps.bitsForPOC);

      if (!slice.isIRAP() && sps.numShortTermRefPicSets > 0u)
      {
        writeFlag(1u); // short_term_ref_pic_set_sps_flag = 1
        if (sps.numShortTermRefPicSets > 1u)
        {
          UInt numBits = 0u;
          while ((1u << numBits) < sps.numShortTermRefPicSets)
          {
            ++numBits;
          }
          writeCode(0u, numBits);
        }
      }
      else
      {
        // IRAP or empty RPS list uses local empty RPS (rpsIdx < 0)
        writeFlag(0u); // short_term_ref_pic_set_sps_flag = 0
        if (sps.numShortTermRefPicSets > 0u)
        {
          writeFlag(0u); // inter_ref_pic_set_prediction_flag = 0
        }
        writeUvlc(0u); // num_negative_pics = 0
        writeUvlc(0u); // num_positive_pics = 0
      }

      if (sps.spsTemporalMVPEnabled)
      {
        writeFlag(slice.enableTMVPFlag ? 1u : 0u);
      }
    }

    if (sps.useSAO)
    {
      writeFlag(slice.getSaoEnabledFlag(CHANNEL_TYPE_LUMA) ? 1u : 0u);
      if (chromaEnabled)
      {
        writeFlag(slice.getSaoEnabledFlag(CHANNEL_TYPE_CHROMA) ? 1u : 0u);
      }
    }

    const Int qpDelta = slice.sliceQp - (pps.picInitQPMinus26 + 26);
    writeSvlc(qpDelta);

    if (pps.deblockingFilterControlPresent)
    {
      if (pps.deblockingFilterOverrideEnabled)
      {
        writeFlag(slice.deblockingFilterOverrideFlag ? 1u : 0u);
      }
      if (slice.deblockingFilterOverrideFlag)
      {
        writeFlag(slice.deblockingFilterDisable ? 1u : 0u);
        if (!slice.deblockingFilterDisable)
        {
          writeSvlc(slice.deblockingFilterBetaOffsetDiv2);
          writeSvlc(slice.deblockingFilterTcOffsetDiv2);
        }
      }
    }

    const bool isSaoEnabled = sps.useSAO && (slice.getSaoEnabledFlag(CHANNEL_TYPE_LUMA) ||
                                             (chromaEnabled && slice.getSaoEnabledFlag(CHANNEL_TYPE_CHROMA)));
    const bool isDbfEnabled = !slice.deblockingFilterDisable;
    if (pps.loopFilterAcrossSlicesEnabled && (isSaoEnabled || isDbfEnabled))
    {
      writeFlag(slice.lfCrossSliceBoundaryFlag ? 1u : 0u);
    }
  }

  codeTilesWPPEntryPoint(slice);
}

void VLCWriter::codeTilesWPPEntryPoint(const Slice& slice)
{
  const bool tilesEnabled = (slice.pps.numTileColumnsMinus1 > 0 || slice.pps.numTileRowsMinus1 > 0);
  if (!tilesEnabled && !slice.pps.entropyCodingSyncEnabled)
  {
    return;
  }

  UInt maxOffset = 0u;
  for (UInt sz : slice.substreamSizes)
  {
    if (sz > maxOffset)
    {
      maxOffset = sz;
    }
  }
  UInt offsetLenMinus1 = 0u;
  while (maxOffset >= (1u << (offsetLenMinus1 + 1u)))
  {
    ++offsetLenMinus1;
    assert(offsetLenMinus1 + 1u < 32u);
  }
  writeUvlc(static_cast<UInt>(slice.substreamSizes.size()));
  if (!slice.substreamSizes.empty())
  {
    writeUvlc(offsetLenMinus1);
    for (UInt sz : slice.substreamSizes)
    {
      assert(sz >= 1u);
      writeCode(sz - 1u, offsetLenMinus1 + 1u);
    }
  }
}
