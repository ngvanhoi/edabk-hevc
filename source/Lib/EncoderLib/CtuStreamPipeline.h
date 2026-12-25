/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_CTUSTREAMPIPELINE_H
#define EDABK_HEVC_ENCODERLIB_CTUSTREAMPIPELINE_H

#include "CommonLib/BitStream.h"
#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "EncLib.h"
#include "EncSampleAdaptiveOffset.h"
#include "NALWriter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class BinEncoder;
class EncSlice;
class FlatEncCu;
class Picture;
struct PictureParams;
struct SequenceParams;

/// 1-pass CTU streaming pipeline for --mode=fast (Issue #14):
///   Stage 1: Intra RDO (pre-DBF Line Buffer)
///   Stage 2: Deblocking Filter (-4,-4 causal delay)
///   Stage 3: Inline fixed-point SAO decision + immediate CABAC CTU coding
///   Stage 4: SAO reconstruction (-5,-5 causal delay directly to outRecPic)
class CtuStreamPipeline
{
public:
  static constexpr UInt kDbfWorkSize_Y = MAX_CU_SIZE + 4u;
  static constexpr UInt kDbfWorkSize_C = (MAX_CU_SIZE >> 1) + 2u;
  static constexpr UInt kSaoWorkSize_Y = MAX_CU_SIZE + 10u;
  static constexpr UInt kSaoWorkSize_C = (MAX_CU_SIZE >> 1) + 8u;
  // Worst-case 8-bit 4:2:0 QP=0 white-noise CABAC bitstream output (~9-11 KiB/CTU)
  // rounded up to 16 KiB/CTU for zero per-CTU FIFO growth across arbitrary content.
  static constexpr std::size_t kMaxCabacBytesPerCtu8Bit   = 16384u;
  static constexpr std::size_t kSliceHeaderReserveBytes = 4096u;

  void init(const SequenceParams& sps, const PictureParams& pps, const EncCfg& cfg);
  void destroy();

  void encodeFrame(Picture&                                      pic,
                   const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                   FlatEncCu&                                    flatEncCu,
                   EncSlice&                                     encSlice,
                   BinEncoder&                                   binEncoder,
                   const StaticRateTable&                        rateTable,
                   std::vector<NalUnitPacket>&                   outAccessUnit,
                   Picture&                                      outRecPic,
                   std::size_t&                                  outTotalBinsInNalUnits,
                   std::size_t&                                  outTotalBytesInVclNalUnits);

private:
  struct DeferredHorSeg
  {
    UInt        x                   = 0;
    UInt        y                   = 0;
    bool        chroma              = false;
    Int         qpP                 = 0;
    Int         qpQ                 = 0;
    bool        deblockingDisable   = false;
    Int         betaOffsetDiv2      = 0;
    Int         tcOffsetDiv2        = 0;
    Int         chromaQpOffsetCb    = 0;
    Int         chromaQpOffsetCr    = 0;
  };

  struct SeamCuMeta
  {
    Int      qp                 = 0;
    uint32_t tileIdx            = 0;
    uint32_t sliceStartCtuTsAddr = 0;
  };

  struct DeferredCornerSao
  {
    bool             valid = false;
    SAOBlkParam      saoParam{};
    SaoBoundaryAvail avail{};
    Area             ctuLumaArea{};
  };

  struct CtuGridCoord
  {
    UInt cx      = 0;
    UInt cy      = 0;
    UInt tileCol = 0;
    UInt tileX0  = 0;
    UInt tileX1  = 0;
  };

  struct CtuContext
  {
    UInt ctuRsAddr = 0;
    UInt cx        = 0;
    UInt cy        = 0;
    UInt tileIdx   = 0;
    UInt tileCol   = 0;
    UInt ctuX0     = 0;
    UInt ctuY0     = 0;
    UInt ctuW      = 0;
    UInt ctuH      = 0;
    Area clippedCtu{};
    bool isLeftOfTile       = false;
    bool isRightOfTile      = false;
    bool crossLeftDbf       = false;
    bool crossRightDbf      = false;
    bool crossAboveDbf      = false;
    bool crossBelowDbf      = false;
    bool crossBelowLeftDbf  = false;
    bool crossAboveRightDbf = false;
    bool deferRightDbf      = false;
    bool deferBelowDbf      = false;
  };

  CtuContext makeCtuContext(const Picture& pic, UInt ctuTsAddr) const;

  void runStage1Intra(Picture&                                      pic,
                      const Slice&                                  curSlice,
                      const CtuContext&                             ctx,
                      const std::array<CPelBuf, MAX_NUM_COMPONENT>& orgFrame,
                      FlatEncCu&                                    flatEncCu);

  void runStage2Deblocking(const Picture&    pic,
                           const Slice&      curSlice,
                           const CtuContext& ctx,
                           const FlatEncCu&  flatEncCu);

  void runStage3SaoDecisionAndCabac(Picture&                       pic,
                                    Slice&                         curSlice,
                                    UInt                           ctuTsAddr,
                                    const CtuContext&              ctx,
                                    const FlatEncCu&               flatEncCu,
                                    EncSlice&                      encSlice,
                                    BinEncoder&                    binEncoder,
                                    const StaticRateTable&         rateTable,
                                    const Bool*                    sliceSaoEnabled,
                                    int64_t                        lambdaYQ16,
                                    const std::array<int64_t, 2>&  lambdaChromaQ16,
                                    const std::array<uint32_t, 2>& chromaWeightQ12,
                                    SAOBlkParam&                   outCodedSao,
                                    SAOBlkParam&                   outReconSao);

  void runStage4SaoRecon(const Picture&     pic,
                         const Slice&       curSlice,
                         const CtuContext&  ctx,
                         const SAOBlkParam& curReconSao,
                         Picture&           outRecPic);

  PelBuf  dbfWorkBuf(ComponentID comp);
  CPelBuf dbfWorkBuf(ComponentID comp) const;
  PelBuf  saoWorkBuf(ComponentID comp);
  CPelBuf saoWorkBuf(ComponentID comp) const;

  void resetFrameLineBuffers();

  SequenceParams m_sps{};
  PictureParams  m_pps{};
  EncCfg         m_cfg{};
  UInt           m_widthInCtus    = 0;
  UInt           m_heightInCtus   = 0;
  UInt           m_numTileCols    = 1;
  UInt           m_numTileRows    = 1;
  bool           m_crossTileSeam  = false;
  bool           m_initialized    = false;
  std::vector<CtuGridCoord> m_ctuGrid;

  // Stage 1: pre-DBF Intra neighbor line buffers.
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT> m_intraAboveRow;
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT> m_intraLeftCol;
  std::array<Pel, MAX_NUM_COMPONENT>              m_intraAboveLeft{};

  // Stage 2: DBF (-4,-4) working buffer + line/left/seam buffers.
  std::array<Pel, kDbfWorkSize_Y * kDbfWorkSize_Y> m_dbfWorkY{};
  std::array<Pel, kDbfWorkSize_C * kDbfWorkSize_C> m_dbfWorkCb{};
  std::array<Pel, kDbfWorkSize_C * kDbfWorkSize_C> m_dbfWorkCr{};
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>  m_dbfAboveRows; // [4/2 rows][W/cw]
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>  m_dbfLeftCols;  // [64/32 rows][4/2 cols]
  std::vector<DeferredHorSeg>                      m_deferredHorSegs;
  std::vector<DeferredHorSeg>                      m_nextDeferredHorSegs;

  // Stage 2 vertical tile seams (only allocated when m_numTileCols > 1 && LFCrossTileBoundaryFlag == 1).
  std::vector<std::array<std::vector<Pel>, MAX_NUM_COMPONENT>> m_dbfTileSeamCols;        // [H/ch][4/2]
  std::vector<std::vector<SeamCuMeta>>                         m_dbfTileSeamLeftMeta;    // [H/4]
  std::vector<std::vector<std::vector<DeferredHorSeg>>>        m_dbfTileSeamDeferredHor; // [heightInCtus][segs]

  // Stage 3: SAO decision line/seam buffers.
  std::vector<SAOBlkParam>              m_saoAboveReconParam;
  SAOBlkParam                           m_saoLeftReconParam{};
  SAOBlkParam                           m_saoAboveLeftReconParam{};
  std::vector<std::vector<SAOBlkParam>> m_saoTileSeamReconParam; // [seam][heightInCtus]

  // Stage 4: SAO (-5,-5) working buffer + line/left/seam buffers.
  std::array<Pel, kSaoWorkSize_Y * kSaoWorkSize_Y>   m_saoWorkY{};
  std::array<Pel, kSaoWorkSize_C * kSaoWorkSize_C>   m_saoWorkCb{};
  std::array<Pel, kSaoWorkSize_C * kSaoWorkSize_C>   m_saoWorkCr{};
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>    m_saoAboveRows; // [2 rows][W/cw]
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>    m_saoLeftCols;  // [68/34 rows][2 cols]
  std::array<std::array<Pel, 4>, MAX_NUM_COMPONENT>  m_saoLeftTopCorner{}; // 2x2 corner before above overwrite
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>    m_saoAboveRightCol; // [widthInCtus][2 cols * (6 Y / 4 C rows)]
  std::vector<DeferredCornerSao>                     m_deferredBlCorner;
  std::vector<std::array<std::vector<Pel>, MAX_NUM_COMPONENT>> m_saoTileSeamCols; // [H/ch][2]

  // Pre-allocated bitstream substream buffers per AU.
  std::vector<OutputBitstream> m_substreams;
  OutputBitstream              m_sliceBs;
#ifndef NDEBUG
  std::vector<std::size_t> m_reservedSubstreamCaps;
  std::size_t              m_reservedSliceBsCap = 0u;
#endif
};

#endif // EDABK_HEVC_ENCODERLIB_CTUSTREAMPIPELINE_H
