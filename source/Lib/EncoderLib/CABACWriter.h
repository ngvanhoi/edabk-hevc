#pragma once

#include "BinEncoder.h"
#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/QuantRDOQ.h"
#include "CommonLib/Unit.h"

class OutputBitstream;
class Picture;
class PictureCodingStructure;
class Slice;
struct SAOBlkParam;
struct SAOOffset;
struct TUEntropyCodingParameters;

struct IntraCoeffSource
{
  const TCoeff* const* tempCoeff[MAX_NUM_COMPONENT] = { nullptr, nullptr, nullptr };
  const TCoeff*        realCoeff[MAX_NUM_COMPONENT] = { nullptr, nullptr, nullptr };
  UInt                 log2MaxTuSize                = 5;
  bool                 useRealCoeff                 = false;
};

class CABACWriter
{
public:
  explicit CABACWriter(BinEncIf& binEncoder) : m_binEncoder(binEncoder) {}

  void      initBitstream(OutputBitstream* bitstream) { m_binEncoder.init(bitstream); }
  void      initCtxModels(const Slice& slice);
  void      start() { m_binEncoder.start(); }
  void      resetBits() { m_binEncoder.resetBits(); }
  UInt      getNumWrittenBits() const { return m_binEncoder.getNumWrittenBits(); }
  UInt      getBinsCoded() const { return m_binEncoder.getBinsCoded(); }
  Ctx&      getCtx() { return m_binEncoder.getCtx(); }
  const Ctx& getCtx() const { return m_binEncoder.getCtx(); }

  void codeSplitFlag(bool splitFlag, UInt ctx);
  void codeTerminatingBit(UInt isLast);
  void codeSliceFinish();

  void codeSAOBlkParam(SAOBlkParam&     saoBlkParam,
                       const BitDepths& bitDepths,
                       const Bool*      sliceEnabled,
                       bool             leftMergeAvail,
                       bool             aboveMergeAvail,
                       bool             onlyEstMergeInfo = false);
  void codeSAOOffsetParam(ComponentID      compIdx,
                          const SAOOffset& ctbParam,
                          bool             sliceEnabled,
                          Int              channelBitDepth);

  void codeIntraCtu(const Picture& pic, UInt ctuAddr, const Slice& slice);

  void estBit(estBitsSbacStruct* estBitsSbac,
              Int                width,
              Int                height,
              ChannelType        chType,
              COEFF_SCAN_TYPE    scanType) const;

  UInt estimateIntraSubtreeBits(const CodingUnit&       cu,
                                const Slice&            slice,
                                bool                    includeLuma,
                                bool                    includeChroma,
                                bool                    codePartSize,
                                Int                     singleLumaPuIdx,
                                const Int               lumaPred[3],
                                const IntraCoeffSource& coeffs);

  UInt estimateIntraChromaBlockBits(const CodingUnit& cu,
                                    ComponentID       comp,
                                    bool              cbf,
                                    bool              transformSkip,
                                    CCoeffBuf         coeff,
                                    const Slice&      slice,
                                    UInt              zOrderInCtu);

  void estimateIntraCuBits(const CodingUnit&       cu,
                           const Slice&            slice,
                           const Int               lumaPreds[4][3],
                           const IntraCoeffSource& coeffs);

  UInt estimateLumaModeBits(const BinEncIf& prevBest, UInt mode, const Int mpm[3]);

private:
  struct CodingCfg
  {
    bool extendedPrecision               = false;
    bool cabacBypassAlignment            = false;
    bool persistentRiceAdaptation        = false;
    bool useTransformSkip                = true;
    UInt log2MaxTransformSkipBlockSize   = 2;
    bool signDataHidingEnabled           = true;
    Int  maxLog2TrDynRange[MAX_NUM_CHANNEL_TYPE] = { 15, 15 };
  };

  using CoeffLookup = CCoeffBuf (*)(const void* ctx, const RQTNode& node, ComponentID comp);

  static CodingCfg makeCodingCfg(const Slice& slice);

  void xWriteCoefRemainExGolomb(UInt symbol,
                                UInt& rParam,
                                bool useLimitedPrefixLength,
                                Int  maxLog2TrDynamicRange);

  void codeTransformSubdivFlag(UInt symbol, UInt ctx);
  void codeLumaDirections(const UInt dir[4], const Int preds[4][NUM_MOST_PROBABLE_MODES], UInt partNum);
  void codeChromaPredMode(const CodingUnit& cu);
  void codeLastSignificantXY(UInt posX, UInt posY, Int width, Int height, ComponentID component, UInt scanIdx);
  void codeCoeffLevels(const TCoeff*                    coeff,
                       UInt                             width,
                       UInt                             height,
                       ComponentID                      compID,
                       const CodingCfg&                 cfg,
                       const TUEntropyCodingParameters& codingParameters,
                       UInt                             riceIndex,
                       bool                             beValid);
  void codeTransformBlock(const CodingUnit& cu,
                          Position          lumaPos,
                          ComponentID       comp,
                          bool              transformSkip,
                          CCoeffBuf         coeff,
                          const CodingCfg&  cfg);
  void codeTransformTree(const CodingUnit& cu,
                         int               nodeIndex,
                         const CodingCfg&  cfg,
                         const void*       coeffCtx,
                         CoeffLookup       lookupCoeff);
  void codeIntraCtuImpl(const PictureCodingStructure& pcs,
                        UInt                          ctuAddr,
                        UInt                          sliceStartTsAddr,
                        UInt                          tileIdx,
                        bool                          isLastCtuInSegment,
                        const CodingCfg&              cfg);
  void codeSubdivAndCbf(const CodingUnit& cu, int nodeIndex, bool includeLuma, bool includeChroma);
  void codeSubtreeCoeffs(const CodingUnit&       cu,
                         int                     nodeIndex,
                         ComponentID             comp,
                         const CodingCfg&        cfg,
                         const IntraCoeffSource& coeffs);

  void codeSAOSign(UInt code);
  void codeSaoMaxUvlc(UInt code, UInt maxSymbol);
  void codeSaoUflc(UInt length, UInt code);
  void codeSaoMerge(UInt code);
  void codeSaoTypeIdx(UInt code);

  void estCBFBit(estBitsSbacStruct* estBitsSbac) const;
  void estSignificantCoeffGroupMapBit(estBitsSbacStruct* estBitsSbac, ChannelType chType) const;
  void estSignificantMapBit(estBitsSbacStruct* estBitsSbac, Int width, Int height, ChannelType chType) const;
  void estLastSignificantPositionBit(estBitsSbacStruct* estBitsSbac,
                                     Int                width,
                                     Int                height,
                                     ChannelType        chType,
                                     COEFF_SCAN_TYPE    scanType) const;
  void estSignificantCoefficientsBit(estBitsSbacStruct* estBitsSbac, ChannelType chType) const;

  BinEncIf& m_binEncoder;
};
