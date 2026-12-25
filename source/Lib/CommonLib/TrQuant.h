#pragma once

#include "QuantRDOQ.h"
#include "Transform.h"
#include "FixedPointQuant.h"

class TrQuant : public QuantRDOQ
{
public:
  TrQuant();
  ~TrQuant() override;

  void init(UInt uiMaxTrSize,
            Bool useRDOQ              = false,
            Bool useRDOQTS            = false,
            Bool useSelectiveRDOQ     = false,
            Bool useTransformSkipFast = false);

  void forwardBlock(const TuQuantParams& params, CPelBuf residual, CoeffBuf coefficients,
                    TCoeff& uiAbsSum, const QpParam& cQP);

  void forwardBlockFixedPoint(const TuQuantParams& params, const StaticRateTable& rateTable,
                              CPelBuf residual, CoeffBuf coefficients, TCoeff& uiAbsSum,
                              const QpParam& cQP, FixedPointQuantOp quantOp = FixedPointQuantOp::Rdoq);

  void inverseBlock(const TuQuantParams& params, PelBuf residual, CCoeffBuf coefficients,
                    const QpParam& cQP);

  bool useTransformSkipFast() const { return m_useTransformSkipFast; }

protected:
  TCoeff* m_plTempCoeff = nullptr;
  Bool    m_useTransformSkipFast = false;
};
