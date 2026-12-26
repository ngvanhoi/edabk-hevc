/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_MODELTESTS_TESTCOMMON_H
#define EDABK_HEVC_MODELTESTS_TESTCOMMON_H

#include "CommonLib/BenchCounters.h"
#include "CommonLib/BitStream.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/Contexts.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/FixedPointQuant.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/Quant.h"
#include "CommonLib/QuantRDOQ.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "CommonLib/Slice.h"
#include "CommonLib/TrQuant.h"
#include "CommonLib/Transform.h"
#include "CommonLib/UnitTools.h"
#include "EncoderLib/BinEncoder.h"
#include "EncoderLib/CABACWriter.h"
#include "EncoderLib/CtuStreamPipeline.h"
#include "EncoderLib/EncLib.h"
#include "EncoderLib/EncSlice.h"
#include "EncoderLib/FlatEncCu.h"
#include "EncoderLib/NALWriter.h"
#include "EncoderLib/StaticRateEstimator.h"
#include "EncoderLib/VLCWriter.h"

#include "../EncApp/EncAppCfg.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define EDABK_HAS_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define EDABK_HAS_ASAN 1
#endif

#ifndef EDABK_HAS_ASAN
extern thread_local uint64_t g_testAllocCount;
extern thread_local bool     g_testTrackAllocs;
#endif

#define TEST_CHECK(cond)                                                                                \
  do                                                                                                    \
  {                                                                                                     \
    if (!(cond))                                                                                        \
    {                                                                                                   \
      std::cerr << "TEST_CHECK failed (" << __FILE__ << ":" << __LINE__ << "): " << #cond << std::endl; \
      std::exit(1);                                                                                     \
    }                                                                                                   \
  } while (false)

inline uint32_t nextXorShift32(uint32_t& state)
{
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

inline Pel nextXorShiftByte(uint32_t& state)
{
  return static_cast<Pel>(nextXorShift32(state) & 0xFFu);
}

void runCoreAndExactTests();
void runFastPipelineTests();
void runOptimizationAndSafetyTests();

#endif // EDABK_HEVC_MODELTESTS_TESTCOMMON_H
