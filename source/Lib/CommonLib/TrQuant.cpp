#include "TrQuant.h"
#include "BenchCounters.h"
#include "ChromaFormat.h"
#include "ContextModelling.h"

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

TrQuant::TrQuant()
{
  m_plTempCoeff = new TCoeff[MAX_CU_SIZE * MAX_CU_SIZE];
}

TrQuant::~TrQuant()
{
  delete[] m_plTempCoeff;
  m_plTempCoeff = nullptr;
}

void TrQuant::init(UInt uiMaxTrSize,
                   Bool bUseRDOQ,
                   Bool bUseRDOQTS,
                   Bool useSelectiveRDOQ,
                   Bool useTransformSkipFast)
{
  m_uiMaxTrSize          = uiMaxTrSize;
  m_useRDOQ              = bUseRDOQ;
  m_useRDOQTS            = bUseRDOQTS;
  m_useSelectiveRDOQ     = useSelectiveRDOQ;
  m_useTransformSkipFast = useTransformSkipFast;
}

void TrQuant::forwardBlock(const TuQuantParams& params, CPelBuf residual, CoeffBuf coefficients,
                           TCoeff& uiAbsSum, const QpParam& cQP)
{
  EDABK_BENCH_INC_TU(residual.width, residual.height);
  assert(residual == coefficients);
  const UInt uiWidth  = residual.width;
  const UInt uiHeight = residual.height;

  // HM scan tables index a packed TU raster. Pack only strided caller views.
  CoeffBuf output = coefficients;
  std::vector<TCoeff> packed;
  if (output.stride != uiWidth)
  {
    packed.resize(output.area());
    coefficients = CoeffBuf(packed.data(), uiWidth, output);
  }

  CoeffBuf transformed(m_plTempCoeff, uiWidth, residual);
  uiAbsSum = 0;

  if (params.isTransquantBypass)
  {
    const Bool rotateResidual = params.rotateResidual;
    const UInt uiSizeMinus1   = (uiWidth * uiHeight) - 1;
    for (UInt y = 0, coefficientIndex = 0; y < uiHeight; ++y)
    {
      for (UInt x = 0; x < uiWidth; ++x, ++coefficientIndex)
      {
        const Pel currentSample = residual.at(x, y);
        coefficients.buf[rotateResidual ? (uiSizeMinus1 - coefficientIndex) : coefficientIndex] = currentSample;
        uiAbsSum += TCoeff(std::abs(currentSample));
      }
    }
  }
  else
  {
    assert(m_uiMaxTrSize >= uiWidth);
    const Int channelBitDepth       = params.channelBitDepth;
    const Int maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;

    if (params.useTransformSkip)
    {
      Int transformShift = getTransformShift(channelBitDepth, params.log2TrSize, maxLog2TrDynamicRange);
      if (params.extendedPrecision)
      {
        transformShift = std::max<Int>(0, transformShift);
      }
      forwardTransformSkip(residual, transformed, transformShift, params.rotateResidual);
    }
    else
    {
      forwardTransform2D(channelBitDepth, params.useDst, residual, transformed, maxLog2TrDynamicRange);
    }

    QuantRDOQ::quant(params, transformed, coefficients, uiAbsSum, cQP);
  }

  if (!packed.empty())
  {
    output.copyFrom(coefficients);
  }
}

void TrQuant::forwardBlockFixedPoint(const TuQuantParams& params, const StaticRateTable& rateTable,
                                     CPelBuf residual, CoeffBuf coefficients, TCoeff& uiAbsSum,
                                     const QpParam& cQP, FixedPointQuantOp quantOp)
{
  EDABK_BENCH_INC_TU(residual.width, residual.height);
  assert(residual == coefficients);
  const UInt uiWidth = residual.width;
  assert(coefficients.stride == uiWidth);
  assert(!params.isTransquantBypass);
  assert(m_uiMaxTrSize >= uiWidth);

  CoeffBuf transformed(m_plTempCoeff, uiWidth, residual);
  uiAbsSum = 0;

  const Int channelBitDepth       = params.channelBitDepth;
  const Int maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;

  if (params.useTransformSkip)
  {
    Int transformShift = getTransformShift(channelBitDepth, params.log2TrSize, maxLog2TrDynamicRange);
    if (params.extendedPrecision)
    {
      transformShift = std::max<Int>(0, transformShift);
    }
    forwardTransformSkip(residual, transformed, transformShift, params.rotateResidual);
  }
  else
  {
    forwardTransform2D(channelBitDepth, params.useDst, residual, transformed, maxLog2TrDynamicRange);
  }

  switch (quantOp)
  {
    case FixedPointQuantOp::Dzq:
      quantIntDzq(params, transformed, coefficients, uiAbsSum, cQP);
      break;
    case FixedPointQuantOp::ParallelRdoq:
      quantIntParallelRdoq(params, rateTable, transformed, coefficients, uiAbsSum, cQP);
      break;
    case FixedPointQuantOp::Rdoq:
    default:
      quantIntRdoq(params, rateTable, transformed, coefficients, uiAbsSum, cQP);
      break;
  }
}

void TrQuant::inverseBlock(const TuQuantParams& params, PelBuf residual, CCoeffBuf coefficients,
                           const QpParam& cQP)
{
  assert(residual == coefficients);
  const UInt uiWidth  = residual.width;
  const UInt uiHeight = residual.height;

  std::vector<TCoeff> packed;
  if (coefficients.stride != uiWidth)
  {
    packed.resize(coefficients.area());
    CoeffBuf raster(packed.data(), uiWidth, coefficients);
    raster.copyFrom(coefficients);
    coefficients = raster;
  }
  CoeffBuf transformed(m_plTempCoeff, uiWidth, residual);

  if (params.isTransquantBypass)
  {
    const Bool rotateResidual = params.rotateResidual;
    const UInt uiSizeMinus1   = (uiWidth * uiHeight) - 1;
    for (UInt y = 0, coefficientIndex = 0; y < uiHeight; ++y)
    {
      for (UInt x = 0; x < uiWidth; ++x, ++coefficientIndex)
      {
        residual.at(x, y) = Pel(coefficients.buf[rotateResidual ? (uiSizeMinus1 - coefficientIndex) : coefficientIndex]);
      }
    }
  }
  else
  {
    Quant::dequant(params, coefficients, transformed, cQP);

    const Int channelBitDepth       = params.channelBitDepth;
    const Int maxLog2TrDynamicRange = params.maxLog2TrDynamicRange;

    if (params.useTransformSkip)
    {
      Int transformShift = getTransformShift(channelBitDepth, params.log2TrSize, maxLog2TrDynamicRange);
      if (params.extendedPrecision)
      {
        transformShift = std::max<Int>(0, transformShift);
      }
      inverseTransformSkip(transformed, residual, transformShift, params.rotateResidual);
    }
    else
    {
      inverseTransform2D(channelBitDepth, params.useDst, transformed, residual, maxLog2TrDynamicRange);
    }
  }
}
