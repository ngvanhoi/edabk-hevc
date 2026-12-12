#pragma once

#include "Buffer.h"
#include "ChromaFormat.h"
#include "CommonDef.h"

#define QP_BITS 15

/// QP struct
struct QpParam
{
  Int Qp;
  Int per;
  Int rem;

  QpParam(Int qpy, ChannelType chType, Int qpBdOffset, Int chromaQPOffset, ChromaFormat chFmt);
};

struct TuQuantParams
{
  ComponentID               compID                   = COMPONENT_Y;
  UInt                      log2TrSize               = 2;
  Int                       scalingListType          = 0;
  Int                       channelBitDepth          = 8;
  Int                       maxLog2TrDynamicRange    = 15;
  Bool                      isIntraSlice             = true;
  Bool                      isIntraCu                = true;
  Bool                      useTransformSkip         = false;
  Bool                      useDst                   = false;
  Bool                      isTransquantBypass       = false;
  Bool                      rotateResidual           = false;
  Bool                      extendedPrecision        = false;
  Bool                      signDataHiding           = false;
  Bool                      persistentRiceAdaptation = false;
  UInt                      golombRiceStatsIdx       = 0;
  Bool                      useRootCbfCtx            = false;
  UInt                      qtCbfCtx                 = 0;
  TUEntropyCodingParameters codingParameters         = {};
};

class Quant
{
public:
  Quant();
  virtual ~Quant();
  Quant(const Quant&)            = delete;
  Quant& operator=(const Quant&) = delete;
  Quant(Quant&&)                 = delete;
  Quant& operator=(Quant&&)      = delete;

  void setLambdas(const Double lambdas[MAX_NUM_COMPONENT])
  {
    for (UInt component = 0; component < MAX_NUM_COMPONENT; ++component)
    {
      m_lambdas[component] = lambdas[component];
    }
  }
  void selectLambda(ComponentID compIdx) { m_dLambda = m_lambdas[compIdx]; }

  virtual void setErrScaleCoeff(UInt, UInt, Int, const Int[MAX_NUM_CHANNEL_TYPE], const BitDepths&) {}

  Int* getQuantCoeff(UInt list, Int qp, UInt size) { return m_quantCoef[size][list][qp]; }
  Int* getDequantCoeff(UInt list, Int qp, UInt size) { return m_dequantCoef[size][list][qp]; }

  void setUseScalingList(Bool bUseScalingList) { m_scalingListEnabledFlag = bUseScalingList; }
  Bool getUseScalingList(UInt width, UInt height, Bool isTransformSkip) const
  {
    return m_scalingListEnabledFlag && (!isTransformSkip || ((width == 4) && (height == 4)));
  }

  void setFlatScalingList(const Int maxLog2TrDynamicRange[MAX_NUM_CHANNEL_TYPE], const BitDepths& bitDepths);
  void xsetFlatScalingList(UInt list, UInt size, Int qp);

protected:
  void signBitHidingHDQ(TCoeff* pQCoef, const TCoeff* pCoef, TCoeff* deltaU,
                        const TUEntropyCodingParameters& codingParameters, Int maxLog2TrDynamicRange);

  void quantScalar(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination,
                   TCoeff& uiAbsSum, const QpParam& cQP);

  Bool needRDOQ(const TuQuantParams& params, CCoeffBuf source, const QpParam& cQP);

  void dequant(const TuQuantParams& params, CCoeffBuf source, CoeffBuf destination, const QpParam& cQP);

  Double  m_lambdas[MAX_NUM_COMPONENT];
  Double  m_dLambda = 0.0;
  UInt    m_uiMaxTrSize = 0;
  Bool    m_scalingListEnabledFlag = false;

  Int*    m_quantCoef[SCALING_LIST_SIZE_NUM][SCALING_LIST_NUM][SCALING_LIST_REM_NUM];
  Int*    m_dequantCoef[SCALING_LIST_SIZE_NUM][SCALING_LIST_NUM][SCALING_LIST_REM_NUM];

private:
  void initScalingListTables();
  void destroyScalingListTables();
};
