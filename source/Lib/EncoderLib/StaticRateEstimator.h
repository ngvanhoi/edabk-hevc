/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_ENCODERLIB_STATICRATEESTIMATOR_H
#define EDABK_HEVC_ENCODERLIB_STATICRATEESTIMATOR_H

#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/Unit.h"

#include <array>
#include <cstdint>

class Slice;
struct BitDepths;
struct SAOBlkParam;
struct SAOOffset;

/// Pure-integer, zero-heap, zero-recursion, CABAC-free Q15 bit estimator for --mode=fast (Issue #13).
namespace StaticRateEstimator
{
uint32_t estimateSplitFlagFracBits(const StaticRateTable& rt, bool splitFlag, UInt ctx);

uint32_t estimateLumaModeFracBits(const StaticRateTable& rt, UInt mode, const Int mpm[NUM_MOST_PROBABLE_MODES]);

uint32_t estimateChromaModeFracBits(const StaticRateTable& rt, UInt chromaIntraMode);

uint32_t estimateCoeffLevelsFracBits(const StaticRateTable&           rt,
                                     const TCoeff*                    coeff,
                                     UInt                             width,
                                     UInt                             height,
                                     ComponentID                      compID,
                                     const Slice&                     slice,
                                     const TUEntropyCodingParameters& codingParameters,
                                     bool                             beValid);

uint32_t estimateTransformBlockFracBits(const StaticRateTable& rt,
                                        const CodingUnit&      cu,
                                        Position               lumaPos,
                                        ComponentID            comp,
                                        bool                   transformSkip,
                                        CCoeffBuf              coeff,
                                        const Slice&           slice);

uint32_t estimateIntraSubtreeFracBits(const StaticRateTable&                             rt,
                                      const CodingUnit&                                  cu,
                                      const Slice&                                       slice,
                                      bool                                               includeLuma,
                                      bool                                               includeChroma,
                                      bool                                               codePartSize,
                                      Int                                                singleLumaPuIdx,
                                      const Int                                          lumaPred[NUM_MOST_PROBABLE_MODES],
                                      const std::array<const TCoeff*, MAX_NUM_COMPONENT>& compCoeffs);

uint32_t estimateIntraChromaBlockFracBits(const StaticRateTable& rt,
                                          const CodingUnit&      cu,
                                          ComponentID            comp,
                                          bool                   cbf,
                                          bool                   transformSkip,
                                          CCoeffBuf              coeff,
                                          const Slice&           slice);

uint32_t estimateIntraCuFracBits(const StaticRateTable&                             rt,
                                 const CodingUnit&                                  cu,
                                 const Slice&                                       slice,
                                 const Int                                          lumaPreds[4][NUM_MOST_PROBABLE_MODES],
                                 const std::array<const TCoeff*, MAX_NUM_COMPONENT>& compCoeffs);

uint32_t estimateSaoOffsetFracBits(const StaticRateTable& rt,
                                   ComponentID            compIdx,
                                   const SAOOffset&       ctbParam,
                                   bool                   sliceEnabled,
                                   Int                    channelBitDepth);

uint32_t estimateSaoBlkParamFracBits(const StaticRateTable& rt,
                                     const SAOBlkParam&     saoBlkParam,
                                     const BitDepths&       bitDepths,
                                     const Bool*            sliceEnabled,
                                     bool                   leftMergeAvail,
                                     bool                   aboveMergeAvail,
                                     bool                   onlyEstMergeInfo);

/// Exact zero-CABAC bin count mirroring CABACWriter::xWriteCoefRemainExGolomb (Issue #47).
uint32_t countCoefRemainExGolombBins(UInt symbol,
                                     UInt rParam,
                                     bool useLimitedPrefixLength,
                                     Int  maxLog2TrDynamicRange);

/// Exact zero-CABAC bin count mirroring CABACWriter::codeCoeffLevels (Issue #47).
/// Returns a conservative upper bound when cabacBypassAlignment is enabled (+1 bin per aligned CG).
uint32_t countCoeffLevelsBins(const TCoeff*                    coeff,
                              UInt                             width,
                              UInt                             height,
                              ComponentID                      compID,
                              const Slice&                     slice,
                              const TUEntropyCodingParameters& codingParameters,
                              bool                             beValid);

/// Exact zero-CABAC RQT header bin count (subdiv, cbf_cb, cbf_cr, cbf_luma) mirroring CABACWriter::codeTransformTree.
/// transform_skip_flag bins are counted per active (cbf == true) TB separately so truncation stays exact.
uint32_t countTransformTreeHeaderBins(const RQTNode* nodes, uint16_t numNodes);
} // namespace StaticRateEstimator

#endif // EDABK_HEVC_ENCODERLIB_STATICRATEESTIMATOR_H
