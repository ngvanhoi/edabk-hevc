#ifndef EDABK_HEVC_COMMONLIB_RDCOST_H
#define EDABK_HEVC_COMMONLIB_RDCOST_H

#include "Buffer.h"
#include "CommonDef.h"

#include <array>

class RdCost
{
protected:
  CostMode                              m_costMode         = COST_STANDARD_LOSSY;
  std::array<Double, MAX_NUM_COMPONENT> m_distortionWeight = { 1.0, 1.0, 1.0 };
  Double                                m_dLambda          = 0.0;
  Double                                m_sqrtLambda       = 0.0;
  std::array<Double, 2>                 m_dLambdaMotionSAD = { 0.0, 0.0 };
  Double                                m_dFrameLambda     = 0.0;

public:
  RdCost()          = default;
  virtual ~RdCost() = default;

  Double calcRdCost(Double numBits, Distortion distortion, DFunc eDFunc = DF_DEFAULT) const;

  Void   setDistortionWeight(const ComponentID compID, const Double distortionWeight) { m_distortionWeight[compID] = distortionWeight; }
  Void   setLambda(Double dLambda, const BitDepths& bitDepths);
  Void   setFrameLambda(Double dLambda) { m_dFrameLambda = dLambda; }

  Double getSqrtLambda() const { return m_sqrtLambda; }
  Void   setCostMode(CostMode m) { m_costMode = m; }

  static Distortion calcSsd(Int bitDepth, CPelBuf org, CPelBuf cur);
  static Distortion calcSad(Int bitDepth, CPelBuf org, CPelBuf cur);
  static Distortion calcHad2x2(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad4x4(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad8x8(const Pel* piOrg, const Pel* piCur, Int iStrideOrg, Int iStrideCur);
  static Distortion calcHad(Int bitDepth, CPelBuf org, CPelBuf cur);

  Distortion calcDistPart(Int bitDepth, CPelBuf cur, CPelBuf org, ComponentID compID, DFunc eDFunc = DF_SSE) const;
};

#endif
