#pragma once

#include "Quant.h"
#include "ContextTables.h"

typedef struct
{
  Int significantCoeffGroupBits[NUM_SIG_CG_FLAG_CTX][2 /*Flag = [0|1]*/];
  Int significantBits[NUM_SIG_FLAG_CTX][2 /*Flag = [0|1]*/];
  Int lastXBits[MAX_NUM_CHANNEL_TYPE][LAST_SIGNIFICANT_GROUPS];
  Int lastYBits[MAX_NUM_CHANNEL_TYPE][LAST_SIGNIFICANT_GROUPS];
  Int m_greaterOneBits[NUM_ONE_FLAG_CTX][2 /*Flag = [0|1]*/];
  Int m_levelAbsBits[NUM_ABS_FLAG_CTX][2 /*Flag = [0|1]*/];

  Int blockCbpBits[NUM_QT_CBF_CTX_SETS * NUM_QT_CBF_CTX_PER_SET][2 /*Flag = [0|1]*/];
  Int blockRootCbpBits[4][2 /*Flag = [0|1]*/];

  Int golombRiceAdaptationStatistics[RExt__GOLOMB_RICE_ADAPTATION_STATISTICS_SETS];
} estBitsSbacStruct;

class QuantRDOQ : public Quant
{
public:
  QuantRDOQ();
  ~QuantRDOQ() override;
  QuantRDOQ(const QuantRDOQ&)            = delete;
  QuantRDOQ& operator=(const QuantRDOQ&) = delete;
  QuantRDOQ(QuantRDOQ&&)                 = delete;
  QuantRDOQ& operator=(QuantRDOQ&&)      = delete;

  estBitsSbacStruct* m_pcEstBitsSbac = nullptr;

  bool useRDOQ() const { return m_useRDOQ; }
  bool useRDOQTS() const { return m_useRDOQTS; }
  void setErrScaleCoeff(UInt list, UInt size, Int qp,
                        const Int maxLog2TrDynamicRange[MAX_NUM_CHANNEL_TYPE],
                        const BitDepths& bitDepths) override;

  Double* getErrScaleCoeff(UInt list, UInt size, Int qp) { return m_errScale[size][list][qp]; }
  Double& getErrScaleCoeffNoScalingList(UInt list, UInt size, Int qp)
  {
    return m_errScaleNoScalingList[size][list][qp];
  }

protected:
  void quant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
             TCoeff& uiAbsSum, const QpParam& cQP);

  void rateDistOptQuant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
                        TCoeff& uiAbsSum, const QpParam& cQP);

  Bool m_useRDOQ          = false;
  Bool m_useRDOQTS        = false;
  Bool m_useSelectiveRDOQ = false;

  Double* m_errScale[SCALING_LIST_SIZE_NUM][SCALING_LIST_NUM][SCALING_LIST_REM_NUM];
  Double  m_errScaleNoScalingList[SCALING_LIST_SIZE_NUM][SCALING_LIST_NUM][SCALING_LIST_REM_NUM];

private:
  void initErrScaleTables();
  void destroyErrScaleTables();

  inline UInt xGetCodedLevel(Double& rd64CodedCost, Double& rd64CodedCost0, Double& rd64CodedCostSig,
                             Intermediate_Int lLevelDouble, UInt uiMaxAbsLevel,
                             UShort ui16CtxNumSig, UShort ui16CtxNumOne, UShort ui16CtxNumAbs,
                             UShort ui16AbsGoRice, UInt c1Idx, UInt c2Idx, Int iQBits,
                             Double errorScale, Bool bLast, Bool useLimitedPrefixLength,
                             Int maxLog2TrDynamicRange) const;

  inline Int xGetICRate(UInt uiAbsLevel, UShort ui16CtxNumOne, UShort ui16CtxNumAbs,
                        UShort ui16AbsGoRice, UInt c1Idx, UInt c2Idx,
                        Bool useLimitedPrefixLength, Int maxLog2TrDynamicRange) const;

  inline Double xGetRateLast(UInt uiPosX, UInt uiPosY, ComponentID component) const;
  inline Double xGetRateSigCoeffGroup(UShort uiSignificanceCoeffGroup, UShort ui16CtxNumSig) const;
  inline Double xGetRateSigCoef(UShort uiSignificance, UShort ui16CtxNumSig) const;
  inline Double xGetICost(Double dRate) const;
  inline Double xGetIEPRate() const;
};
