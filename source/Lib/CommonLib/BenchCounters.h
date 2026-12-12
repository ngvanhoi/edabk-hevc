/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_BENCHCOUNTERS_H
#define EDABK_HEVC_COMMONLIB_BENCHCOUNTERS_H

#include <cstdint>

#ifdef EDABK_ENABLE_BENCH_COUNTERS
struct BenchCounters
{
  uint64_t ctuCalls         = 0;
  uint64_t tuCalls          = 0;
  uint64_t curCtuTuCalls    = 0;
  uint64_t maxTuCallsPerCtu = 0;
  uint64_t rdoqCalls        = 0;
  uint64_t cabacEstCalls    = 0;
  uint64_t cabacEstBitCalls = 0;

  static BenchCounters& instance()
  {
    thread_local static BenchCounters counters;
    return counters;
  }

  void reset()
  {
    ctuCalls         = 0;
    tuCalls          = 0;
    curCtuTuCalls    = 0;
    maxTuCallsPerCtu = 0;
    rdoqCalls        = 0;
    cabacEstCalls    = 0;
    cabacEstBitCalls = 0;
  }

  void beginCtu()
  {
    ++ctuCalls;
    curCtuTuCalls = 0;
  }

  void incTu()
  {
    ++tuCalls;
    ++curCtuTuCalls;
    if (curCtuTuCalls > maxTuCallsPerCtu)
    {
      maxTuCallsPerCtu = curCtuTuCalls;
    }
  }
};

#define EDABK_BENCH_INC_CTU()          (BenchCounters::instance().beginCtu())
#define EDABK_BENCH_INC_TU()           (BenchCounters::instance().incTu())
#define EDABK_BENCH_INC_RDOQ()         (++BenchCounters::instance().rdoqCalls)
#define EDABK_BENCH_INC_CABAC_EST()    (++BenchCounters::instance().cabacEstCalls)
#define EDABK_BENCH_INC_CABAC_ESTBIT() (++BenchCounters::instance().cabacEstBitCalls)
#else
#define EDABK_BENCH_INC_CTU()          ((void)0)
#define EDABK_BENCH_INC_TU()           ((void)0)
#define EDABK_BENCH_INC_RDOQ()         ((void)0)
#define EDABK_BENCH_INC_CABAC_EST()    ((void)0)
#define EDABK_BENCH_INC_CABAC_ESTBIT() ((void)0)
#endif

#endif
