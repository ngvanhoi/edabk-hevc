#pragma once

#include "Buffer.h"

void forwardTransform2D(Int channelBitDepth, bool useDST, CPelBuf residual, CoeffBuf transformed,
                        Int maxLog2TrDynamicRange);

void inverseTransform2D(Int channelBitDepth, bool useDST, CCoeffBuf transformed, PelBuf residual,
                        Int maxLog2TrDynamicRange);

void forwardTransformSkip(CPelBuf residual, CoeffBuf transformed, Int transformShift,
                          bool rotateResidual = false);

void inverseTransformSkip(CCoeffBuf transformed, PelBuf residual, Int transformShift,
                          bool rotateResidual = false);
