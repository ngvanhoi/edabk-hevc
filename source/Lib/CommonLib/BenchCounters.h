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
  uint64_t ctuCalls             = 0;
  uint64_t tuCalls              = 0;
  uint64_t curCtuTuCalls        = 0;
  uint64_t maxTuCallsPerCtu     = 0;
  uint64_t rdoqCalls            = 0;
  uint64_t cabacEstCalls        = 0;
  uint64_t cabacEstBitCalls     = 0;
  uint64_t rmdCalls             = 0;
  uint64_t curCtuRmdCalls       = 0;
  uint64_t maxRmdCallsPerCtu    = 0;
  uint64_t rmdCandidateCount    = 0;
  uint64_t maxRmdCandidatesPerPu = 0;
  uint64_t satdSamples               = 0;
  uint64_t curCtuSatdSamples         = 0;
  uint64_t maxSatdSamplesPerCtu      = 0;
  uint64_t stage1SatdSamples         = 0;
  uint64_t curCtuStage1SatdSamples   = 0;
  uint64_t maxStage1SatdSamplesPerCtu = 0;
  uint64_t lateSatdSamples           = 0;
  uint64_t curCtuLateSatdSamples     = 0;
  uint64_t maxLateSatdSamplesPerCtu  = 0;
  uint64_t preAnalysisPus            = 0;
  uint64_t usedPreAnalysisPus        = 0;
  uint64_t wastedSatdSamples         = 0;
  uint64_t stage2RmdPus              = 0;
  uint64_t mpm0MissCount             = 0;
  uint64_t tuSamples                 = 0;
  uint64_t curCtuTuSamples      = 0;
  uint64_t maxTuSamplesPerCtu   = 0;
  uint64_t tuCountBySize[4]{};
  uint64_t curCtuTuCountBySize[4]{};
  uint64_t maxTuCountBySizePerCtu[4]{};

  static BenchCounters& instance()
  {
    thread_local static BenchCounters counters;
    return counters;
  }

  void reset()
  {
    ctuCalls             = 0;
    tuCalls              = 0;
    curCtuTuCalls        = 0;
    maxTuCallsPerCtu     = 0;
    rdoqCalls            = 0;
    cabacEstCalls        = 0;
    cabacEstBitCalls     = 0;
    rmdCalls             = 0;
    curCtuRmdCalls       = 0;
    maxRmdCallsPerCtu    = 0;
    rmdCandidateCount    = 0;
    maxRmdCandidatesPerPu = 0;
    satdSamples                = 0;
    curCtuSatdSamples          = 0;
    maxSatdSamplesPerCtu       = 0;
    stage1SatdSamples          = 0;
    curCtuStage1SatdSamples    = 0;
    maxStage1SatdSamplesPerCtu = 0;
    lateSatdSamples            = 0;
    curCtuLateSatdSamples      = 0;
    maxLateSatdSamplesPerCtu   = 0;
    preAnalysisPus             = 0;
    usedPreAnalysisPus         = 0;
    wastedSatdSamples          = 0;
    stage2RmdPus               = 0;
    mpm0MissCount              = 0;
    tuSamples                  = 0;
    curCtuTuSamples      = 0;
    maxTuSamplesPerCtu   = 0;
    for (int i = 0; i < 4; ++i)
    {
      tuCountBySize[i]          = 0;
      curCtuTuCountBySize[i]    = 0;
      maxTuCountBySizePerCtu[i] = 0;
    }
  }

  void beginCtu()
  {
    ++ctuCalls;
    curCtuTuCalls     = 0;
    curCtuRmdCalls    = 0;
    curCtuSatdSamples       = 0;
    curCtuStage1SatdSamples = 0;
    curCtuLateSatdSamples   = 0;
    curCtuTuSamples         = 0;
    for (int i = 0; i < 4; ++i)
    {
      curCtuTuCountBySize[i] = 0;
    }
  }

  void incTu(uint32_t width, uint32_t height)
  {
    ++tuCalls;
    ++curCtuTuCalls;
    if (curCtuTuCalls > maxTuCallsPerCtu)
    {
      maxTuCallsPerCtu = curCtuTuCalls;
    }
    const uint64_t area = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    tuSamples += area;
    curCtuTuSamples += area;
    if (curCtuTuSamples > maxTuSamplesPerCtu)
    {
      maxTuSamplesPerCtu = curCtuTuSamples;
    }
    if (width == height)
    {
      int bucket = -1;
      if (width == 4u)       bucket = 0;
      else if (width == 8u)  bucket = 1;
      else if (width == 16u) bucket = 2;
      else if (width == 32u) bucket = 3;
      if (bucket >= 0)
      {
        ++tuCountBySize[bucket];
        ++curCtuTuCountBySize[bucket];
        if (curCtuTuCountBySize[bucket] > maxTuCountBySizePerCtu[bucket])
        {
          maxTuCountBySizePerCtu[bucket] = curCtuTuCountBySize[bucket];
        }
      }
    }
  }

  void incRmd()
  {
    ++rmdCalls;
    ++curCtuRmdCalls;
    if (curCtuRmdCalls > maxRmdCallsPerCtu)
    {
      maxRmdCallsPerCtu = curCtuRmdCalls;
    }
  }

  void addRmdCandidates(uint32_t count)
  {
    rmdCandidateCount += static_cast<uint64_t>(count);
    if (static_cast<uint64_t>(count) > maxRmdCandidatesPerPu)
    {
      maxRmdCandidatesPerPu = static_cast<uint64_t>(count);
    }
  }

  void addSatdSamples(uint32_t width, uint32_t height)
  {
    const uint64_t samples = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    satdSamples += samples;
    curCtuSatdSamples += samples;
    if (curCtuSatdSamples > maxSatdSamplesPerCtu)
    {
      maxSatdSamplesPerCtu = curCtuSatdSamples;
    }
  }

  void addStage1SatdSamples(uint32_t width, uint32_t height)
  {
    const uint64_t samples = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    stage1SatdSamples += samples;
    curCtuStage1SatdSamples += samples;
    if (curCtuStage1SatdSamples > maxStage1SatdSamplesPerCtu)
    {
      maxStage1SatdSamplesPerCtu = curCtuStage1SatdSamples;
    }
    addSatdSamples(width, height);
  }

  void addLateSatdSamples(uint32_t width, uint32_t height)
  {
    const uint64_t samples = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    lateSatdSamples += samples;
    curCtuLateSatdSamples += samples;
    if (curCtuLateSatdSamples > maxLateSatdSamplesPerCtu)
    {
      maxLateSatdSamplesPerCtu = curCtuLateSatdSamples;
    }
    addSatdSamples(width, height);
  }

  void recordPreAnalysisUsage(uint32_t prePus, uint32_t usedPus, uint64_t wastedSatd)
  {
    preAnalysisPus += prePus;
    usedPreAnalysisPus += usedPus;
    wastedSatdSamples += wastedSatd;
  }

  void recordStage2Mpm0(bool hit)
  {
    ++stage2RmdPus;
    if (!hit)
    {
      ++mpm0MissCount;
    }
  }
};

#define EDABK_BENCH_INC_CTU()                      (BenchCounters::instance().beginCtu())
#define EDABK_BENCH_INC_TU(w, h)                   (BenchCounters::instance().incTu((w), (h)))
#define EDABK_BENCH_INC_RDOQ()                     (++BenchCounters::instance().rdoqCalls)
#define EDABK_BENCH_INC_CABAC_EST()                (++BenchCounters::instance().cabacEstCalls)
#define EDABK_BENCH_INC_CABAC_ESTBIT()             (++BenchCounters::instance().cabacEstBitCalls)
#define EDABK_BENCH_INC_RMD()                      (BenchCounters::instance().incRmd())
#define EDABK_BENCH_ADD_RMD_CANDIDATES(n)          (BenchCounters::instance().addRmdCandidates((n)))
#define EDABK_BENCH_ADD_SATD_SAMPLES(w, h)         (BenchCounters::instance().addSatdSamples((w), (h)))
#define EDABK_BENCH_ADD_STAGE1_SATD_SAMPLES(w, h)  (BenchCounters::instance().addStage1SatdSamples((w), (h)))
#define EDABK_BENCH_ADD_LATE_SATD_SAMPLES(w, h)    (BenchCounters::instance().addLateSatdSamples((w), (h)))
#define EDABK_BENCH_RECORD_PRE_USAGE(p, u, w)      (BenchCounters::instance().recordPreAnalysisUsage((p), (u), (w)))
#define EDABK_BENCH_RECORD_STAGE2_MPM0(hit)        (BenchCounters::instance().recordStage2Mpm0((hit)))
#else
#define EDABK_BENCH_INC_CTU()                      ((void)0)
#define EDABK_BENCH_INC_TU(w, h)                   ((void)0)
#define EDABK_BENCH_INC_RDOQ()                     ((void)0)
#define EDABK_BENCH_INC_CABAC_EST()                ((void)0)
#define EDABK_BENCH_INC_CABAC_ESTBIT()             ((void)0)
#define EDABK_BENCH_INC_RMD()                      ((void)0)
#define EDABK_BENCH_ADD_RMD_CANDIDATES(n)          ((void)0)
#define EDABK_BENCH_ADD_SATD_SAMPLES(w, h)         ((void)0)
#define EDABK_BENCH_ADD_STAGE1_SATD_SAMPLES(w, h)  ((void)0)
#define EDABK_BENCH_ADD_LATE_SATD_SAMPLES(w, h)    ((void)0)
#define EDABK_BENCH_RECORD_PRE_USAGE(p, u, w)      ((void)0)
#define EDABK_BENCH_RECORD_STAGE2_MPM0(hit)        ((void)0)
#endif

#endif
