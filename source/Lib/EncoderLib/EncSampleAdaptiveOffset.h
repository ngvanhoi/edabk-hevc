/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_ENCSAMPLEADAPTIVEOFFSET_H
#define EDABK_HEVC_ENCODERLIB_ENCSAMPLEADAPTIVEOFFSET_H

#include "BinEncoder.h"
#include "CABACWriter.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "CommonLib/FixedPointQuant.h"

#include <array>
#include <vector>

class Picture;
class Slice;
struct SAOBlkParam;

enum SaoCabacStateLabel
{
  SAO_CABAC_PIC_INIT = 0,
  SAO_CABAC_BLK_CUR,
  SAO_CABAC_BLK_NEXT,
  SAO_CABAC_BLK_MID,
  SAO_CABAC_BLK_TEMP,
  NUM_SAO_CABAC_LABELS
};

struct SaoStatData
{
  std::array<Int64, MAX_NUM_SAO_CLASSES> diff{};
  std::array<Int64, MAX_NUM_SAO_CLASSES> count{};

  void reset();
  SaoStatData& operator+=(const SaoStatData& src);
};

class EncSampleAdaptiveOffset : public SampleAdaptiveOffset
{
public:
  using CtuSaoStats = std::array<std::array<SaoStatData, NUM_SAO_NEW_TYPES>, MAX_NUM_COMPONENT>;

  EncSampleAdaptiveOffset()           = default;
  ~EncSampleAdaptiveOffset() override = default;

  void createEncData(bool isPreDBFSamplesUsed);
  void destroyEncData();
  void initRDOCabacCoder(const Slice& slice);

  void getPreDBFStatistics(const Picture& pic);
  void processPicture(Picture&      pic,
                      Bool          sliceEnabled[MAX_NUM_COMPONENT],
                      const Double* lambdas,
                      bool          testSAODisableAtPictureLevel,
                      Double        saoEncodingRate,
                      Double        saoEncodingRateChroma,
                      bool          isPreDBFSamplesUsed);

  void processPictureFixedPoint(Picture&               pic,
                          Bool                   sliceEnabled[MAX_NUM_COMPONENT],
                          const StaticRateTable& rateTable,
                          bool                   testSAODisableAtPictureLevel,
                          bool                   isPreDBFSamplesUsed);

  static void collectCtuStatsStreaming(ChromaFormat                                   chromaFmt,
                                       const BitDepths&                               depths,
                                       bool                                           usePreDbfStrip,
                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  orgCtu,
                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  postDbfWindow,
                                       const std::array<Position, MAX_NUM_COMPONENT>& postDbfOrig,
                                       const std::array<CPelBuf, MAX_NUM_COMPONENT>&  preDbfCtu,
                                       const Area&                                    ctuLumaArea,
                                       const SaoBoundaryAvail&                        postDbfAvail,
                                       bool                                           deferRight,
                                       bool                                           deferBelow,
                                       CtuSaoStats&                                   outStats);

  static void decideSingleCtuFixedPoint(ChromaFormat           chromaFmt,
                                        const BitDepths&       depths,
                                        const Bool             sliceEnabled[MAX_NUM_COMPONENT],
                                        const CtuSaoStats&     ctuStats,
                                        const StaticRateTable& rateTable,
                                        int64_t                lambdaYQ16,
                                        int64_t                lambdaCQ16,
                                        uint32_t               chromaWeightQ12,
                                        const SAOBlkParam*     leftReconParam,
                                        const SAOBlkParam*     aboveReconParam,
                                        SAOBlkParam&           outCodedParam,
                                        SAOBlkParam&           outReconParam);

private:
  void getStatistics(std::vector<CtuSaoStats>& blkStats,
                     const Picture&            pic,
                     bool                      useTempPlanes,
                     bool                      isCalculatePreDeblockSamples);
  void addPreDBFStatistics(std::vector<CtuSaoStats>& blkStats) const;
  void getBlkStats(ComponentID             compIdx,
                   Int                     channelBitDepth,
                   SaoStatData*            statsDataTypes,
                   CPelBuf                 src,
                   CPelBuf                 org,
                   const SaoBoundaryAvail& avail,
                   bool                    isCalculatePreDeblockSamples);

  void decidePicParams(Bool*  sliceEnabled,
                       Int    picTempLayer,
                       Double saoEncodingRate,
                       Double saoEncodingRateChroma) const;

  void decideBlkParams(Picture&                        pic,
                       Bool*                           sliceEnabled,
                       const std::vector<CtuSaoStats>& blkStats,
                       SAOBlkParam*                    reconParams,
                       SAOBlkParam*                    codedParams,
                       bool                            testSAODisableAtPictureLevel,
                       Double                          saoEncodingRate,
                       Double                          saoEncodingRateChroma);

  void deriveModeNewRDO(const BitDepths&                bitDepths,
                        Int                             ctuRsAddr,
                        SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                        const Bool*                     sliceEnabled,
                        const std::vector<CtuSaoStats>& blkStats,
                        SAOBlkParam&                    modeParam,
                        Double&                         modeNormCost,
                        SaoCabacStateLabel              inCabacLabel);

  void deriveModeMergeRDO(const BitDepths&                bitDepths,
                          Int                             ctuRsAddr,
                          SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                          const Bool*                     sliceEnabled,
                          const std::vector<CtuSaoStats>& blkStats,
                          SAOBlkParam&                    modeParam,
                          Double&                         modeNormCost,
                          SaoCabacStateLabel              inCabacLabel);

  Int64 getDistortion(Int                channelBitDepth,
                      Int                typeIdc,
                      Int                typeAuxInfo,
                      const Int*         invQuantOffset,
                      const SaoStatData& statData) const;

  void deriveOffsets(ComponentID        compIdx,
                     Int                channelBitDepth,
                     Int                typeIdc,
                     const SaoStatData& statData,
                     Int*               quantOffsets,
                     Int&               typeAuxInfo) const;

  static Int64 estSaoDist(Int64 count, Int64 offset, Int64 diffSum, Int shift);
  static Int   estIterOffset(Int     typeIdx,
                             Double  lambda,
                             Int     offsetInput,
                             Int64   count,
                             Int64   diffSum,
                             Int     shift,
                             Int     bitIncrease,
                             Int64&  bestDist,
                             Double& bestCost,
                             Int     offsetTh);

  void deriveOffsetsFixedPoint(ComponentID        compIdx,
                         Int                channelBitDepth,
                         Int                typeIdc,
                         int64_t            lambdaQ16,
                         const SaoStatData& statData,
                         Int*               quantOffsets,
                         Int&               typeAuxInfo) const;

  static Int estIterOffsetFixedPoint(Int     typeIdx,
                               int64_t lambdaQ16,
                               Int     offsetInput,
                               Int64   count,
                               Int64   diffSum,
                               Int     shift,
                               Int     bitIncrease,
                               Int64&  bestDist,
                               int64_t& bestCostQ16,
                               Int     offsetTh);

  void deriveModeNewFixedPoint(const BitDepths&                bitDepths,
                         Int                             ctuRsAddr,
                         SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                         const Bool*                     sliceEnabled,
                         const std::vector<CtuSaoStats>& blkStats,
                         const StaticRateTable&          rateTable,
                         int64_t                         lambdaYQ16,
                         int64_t                         lambdaCQ16,
                         uint32_t                        chromaWeightQ12,
                         SAOBlkParam&                    modeParam,
                         int64_t&                        modeNormCostQ16) const;

  void deriveModeMergeFixedPoint(const BitDepths&                bitDepths,
                           Int                             ctuRsAddr,
                           SAOBlkParam*                    mergeList[NUM_SAO_MERGE_TYPES],
                           const Bool*                     sliceEnabled,
                           const std::vector<CtuSaoStats>& blkStats,
                           const StaticRateTable&          rateTable,
                           int64_t                         lambdaYQ16,
                           uint32_t                        chromaWeightQ12,
                           SAOBlkParam&                    modeParam,
                           int64_t&                        modeNormCostQ16) const;

  void decideBlkParamsFixedPoint(Picture&                        pic,
                           Bool*                           sliceEnabled,
                           const std::vector<CtuSaoStats>& blkStats,
                           const StaticRateTable&          rateTable,
                           int64_t                         lambdaYQ16,
                           int64_t                         lambdaCQ16,
                           uint32_t                        chromaWeightQ12,
                           SAOBlkParam*                    reconParams,
                           SAOBlkParam*                    codedParams,
                           bool                            testSAODisableAtPictureLevel);

  BitEstimator                                       m_goOnState;
  std::array<BitEstimator, NUM_SAO_CABAC_LABELS>     m_rdStates;
  Double                                             m_lambda[MAX_NUM_COMPONENT]{};
  std::vector<CtuSaoStats>                           m_statData;
  std::vector<CtuSaoStats>                           m_preDBFstatData;
  std::vector<SAOBlkParam>                           m_reconParams;
  Double                                             m_saoDisabledRate[MAX_NUM_COMPONENT][MAX_TLAYER]{};
  Int                                                m_skipLinesR[MAX_NUM_COMPONENT][NUM_SAO_NEW_TYPES]{};
  Int                                                m_skipLinesB[MAX_NUM_COMPONENT][NUM_SAO_NEW_TYPES]{};
};

#endif
