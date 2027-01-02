/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncAppCfg.h"
#include "CommonLib/BenchCounters.h"
#include "EncoderLib/EncLib.h"
#include "EncoderLib/NALWriter.h"
#include "YuvIO.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <system_error>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace
{
void printUsage(const char* prog)
{
  std::cout << "Usage: " << prog << " -c <encoder_intra_main.cfg> -i <in.yuv> -wdt <W> -hgt <H> "
            << "-fr <fps> -f <frames> -q <QP> -b <str.bin> [-o <rec.yuv>] [--mode=exact|fast]\n";
}

bool areSameFilePath(const std::string& pathA, const std::string& pathB)
{
  if (pathA.empty() || pathB.empty())
  {
    return false;
  }
  std::error_code ecA, ecB, ecEq;
  const bool      existsA = std::filesystem::exists(pathA, ecA);
  const bool      existsB = std::filesystem::exists(pathB, ecB);
  if (!ecA && !ecB && existsA && existsB)
  {
    if (std::filesystem::equivalent(pathA, pathB, ecEq) && !ecEq)
    {
      return true;
    }
  }
  // A new filename without an existing prefix can stay relative under weakly_canonical.
  const auto absA = std::filesystem::absolute(pathA, ecA);
  const auto absB = std::filesystem::absolute(pathB, ecB);
  if (ecA || ecB)
  {
    return false;
  }
  const auto canonA = std::filesystem::weakly_canonical(absA, ecA);
  const auto canonB = std::filesystem::weakly_canonical(absB, ecB);
  return !ecA && !ecB && canonA == canonB;
}

bool canOpenOutputPath(const std::string& path)
{
  if (path.empty())
  {
    return false;
  }
  std::error_code             ec;
  const std::filesystem::path fsPath(path);
  // Two distinct names can still create the same target through a dangling symlink.
  if (std::filesystem::is_symlink(fsPath, ec) && !std::filesystem::exists(fsPath, ec))
  {
    return false;
  }
  if (std::filesystem::is_directory(fsPath, ec))
  {
    return false;
  }
  const std::filesystem::path parent = fsPath.parent_path();
  if (!parent.empty() && !std::filesystem::is_directory(parent, ec))
  {
    return false;
  }
#if defined(__unix__) || defined(__APPLE__)
  if (std::filesystem::exists(fsPath, ec))
  {
    if (::access(path.c_str(), W_OK) != 0)
    {
      return false;
    }
  }
  else
  {
    const std::string parentDir = parent.empty() ? std::string(".") : parent.string();
    if (::access(parentDir.c_str(), W_OK) != 0)
    {
      return false;
    }
  }
#endif
  return true;
}
} // namespace

int main(int argc, char* argv[])
{
  EncAppOptions opts;
  std::string   errMsg;
  if (!parseEncAppArgs(argc, argv, opts, errMsg))
  {
    std::cerr << "Error: " << errMsg << "\n";
    return 1;
  }
  if (opts.helpRequested)
  {
    printUsage(argv[0]);
    return 0;
  }

  if (opts.enc.mode == EncMode::Fast && (!opts.enc.useRDOQ || !opts.enc.useRDOQTS))
  {
    std::cerr << "Warning: --mode=fast always uses integer RDOQ. RDOQ and RDOQTS only control --mode=exact.\n";
  }

  const bool writeRecon = !opts.reconFile.empty();
  if (areSameFilePath(opts.inputFile, opts.bitstreamFile))
  {
    std::cerr << "Error: bitstream output path matches input YUV '" << opts.bitstreamFile << "'\n";
    return 1;
  }
  if (writeRecon && areSameFilePath(opts.inputFile, opts.reconFile))
  {
    std::cerr << "Error: recon output path matches input YUV '" << opts.reconFile << "'\n";
    return 1;
  }
  if (writeRecon && areSameFilePath(opts.bitstreamFile, opts.reconFile))
  {
    std::cerr << "Error: bitstream and recon output paths must be distinct ('" << opts.bitstreamFile << "')\n";
    return 1;
  }
  for (const std::string& cfgFile : opts.configFiles)
  {
    if (areSameFilePath(cfgFile, opts.bitstreamFile))
    {
      std::cerr << "Error: bitstream output path matches config file '" << opts.bitstreamFile << "'\n";
      return 1;
    }
    if (writeRecon && areSameFilePath(cfgFile, opts.reconFile))
    {
      std::cerr << "Error: recon output path matches config file '" << opts.reconFile << "'\n";
      return 1;
    }
  }

  YuvFrameReader reader;
  if (!reader.open(opts.inputFile, opts.inputWidth, opts.inputHeight, opts.frameSkip))
  {
    std::cerr << "Error: failed to open input YUV '" << opts.inputFile << "'\n";
    return 1;
  }

  if (!canOpenOutputPath(opts.bitstreamFile))
  {
    std::cerr << "Error: cannot open output bitstream '" << opts.bitstreamFile << "'\n";
    return 1;
  }
  if (writeRecon && !canOpenOutputPath(opts.reconFile))
  {
    std::cerr << "Error: cannot open recon YUV '" << opts.reconFile << "'\n";
    return 1;
  }

  EncLib encoder;
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  BenchCounters::instance().reset();
#endif
  if (!encoder.init(opts.enc, &errMsg))
  {
    std::cerr << "Error: " << errMsg << "\n";
    return 1;
  }

  {
    std::error_code ec;
    if (std::filesystem::is_regular_file(opts.inputFile, ec) && !ec)
    {
      const uint64_t fileSize   = std::filesystem::file_size(opts.inputFile, ec);
      const uint64_t yBytes     = static_cast<uint64_t>(opts.inputWidth) * static_cast<uint64_t>(opts.inputHeight);
      const uint64_t uvBytes    = static_cast<uint64_t>(opts.inputWidth / 2) * static_cast<uint64_t>(opts.inputHeight / 2);
      const uint64_t frameBytes = yBytes + 2u * uvBytes;
      const uint64_t totalF     = static_cast<uint64_t>(opts.frameSkip) + static_cast<uint64_t>(opts.enc.framesToBeEncoded);
      const bool     tooShort   = ec || frameBytes == 0u ||
                                  totalF > (std::numeric_limits<uint64_t>::max() / frameBytes) ||
                                  (totalF * frameBytes) > fileSize;
      if (tooShort)
      {
        std::cerr << "Error: input YUV '" << opts.inputFile << "' is shorter than requested frames\n";
        encoder.destroy();
        return 1;
      }
    }
  }

  if (!reader.readNextFrame())
  {
    std::cerr << "Error: unexpected EOF reading frame POC 0\n";
    encoder.destroy();
    return 1;
  }

  YuvFrameWriter reconWriter;
  if (writeRecon && !reconWriter.open(opts.reconFile, opts.inputWidth, opts.inputHeight))
  {
    std::cerr << "Error: failed to open recon YUV '" << opts.reconFile << "'\n";
    encoder.destroy();
    return 1;
  }

  std::ofstream bsOut(opts.bitstreamFile, std::ios::binary | std::ios::trunc);
  if (!bsOut)
  {
    std::cerr << "Error: failed to open output bitstream '" << opts.bitstreamFile << "'\n";
    encoder.destroy();
    return 1;
  }

  std::vector<NalUnitPacket> accessUnit;
  Picture                    recPic;
  UInt64                     totalBits = 0u;

  for (Int poc = 0; poc < opts.enc.framesToBeEncoded; ++poc)
  {
    if (poc > 0 && !reader.readNextFrame())
    {
      std::cerr << "Error: unexpected EOF reading frame POC " << poc << "\n";
      encoder.destroy();
      return 1;
    }

    EncFrameStats stats;
    encoder.encodePicture(poc, reader.planeViews(), accessUnit, recPic, &stats);
    writeAnnexB(bsOut, accessUnit);
    if (!bsOut)
    {
      std::cerr << "Error: failed writing bitstream '" << opts.bitstreamFile << "'\n";
      encoder.destroy();
      return 1;
    }
    if (writeRecon && !reconWriter.writeFrame(recPic))
    {
      std::cerr << "Error: failed writing recon frame POC " << poc << "\n";
      encoder.destroy();
      return 1;
    }

    totalBits += stats.bits;
    std::printf("POC %4d TId: 0 ( I-SLICE, QP %d ) %10llu bits [NAL %d]\n",
                stats.poc,
                stats.qp,
                static_cast<unsigned long long>(stats.bits),
                static_cast<int>(stats.nalUnitType));
  }

  bsOut.flush();
  bsOut.close();
  if (!bsOut)
  {
    std::cerr << "Error: failed flushing/closing bitstream '" << opts.bitstreamFile << "'\n";
    encoder.destroy();
    return 1;
  }
  encoder.destroy();
  std::printf("Total Frames: %d, Total Bits: %llu\n",
              opts.enc.framesToBeEncoded,
              static_cast<unsigned long long>(totalBits));
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  {
    const BenchCounters& bc       = BenchCounters::instance();
    const double         ctus     = (bc.ctuCalls > 0u) ? static_cast<double>(bc.ctuCalls) : 1.0;
    const double         rmds     = (bc.rmdCalls > 0u) ? static_cast<double>(bc.rmdCalls) : 1.0;
    const double         s2Pus    = (bc.stage2RmdPus > 0u) ? static_cast<double>(bc.stage2RmdPus) : 1.0;
    const double         mpm0Miss = (static_cast<double>(bc.mpm0MissCount) * 100.0) / s2Pus;
    const uint64_t       totalCabacBins = bc.cabacCtxBins + bc.cabacEpBins + bc.cabacTrmBins;
    auto calcTileImbalance = [](const uint64_t* arr, uint32_t nTiles) -> double
    {
      const uint32_t tracked = std::min<uint32_t>(nTiles, BenchCounters::kMaxTrackedTiles);
      if (tracked <= 1u)
      {
        return 1.0;
      }
      uint64_t sum    = 0u;
      uint64_t maxVal = 0u;
      for (uint32_t t = 0u; t < tracked; ++t)
      {
        sum += arr[t];
        if (arr[t] > maxVal)
        {
          maxVal = arr[t];
        }
      }
      if (sum == 0u)
      {
        return 1.0;
      }
      return (static_cast<double>(maxVal) * static_cast<double>(tracked)) / static_cast<double>(sum);
    };
    const double tileTuImb   = calcTileImbalance(bc.tileTuCalls, bc.numTiles);
    const double tileSatdImb = calcTileImbalance(bc.tileSatdSamples, bc.numTiles);
    const double tileBinsImb = calcTileImbalance(bc.tileCabacBins, bc.numTiles);
    std::printf("BenchStats: CTUs=%llu TU_calls=%llu TU_calls/CTU=%.2f max_TU_calls/CTU=%llu RDOQ_calls=%llu RDOQ_calls/CTU=%.2f CABAC_est_calls=%llu CABAC_est_calls/CTU=%.2f CABAC_estBit_calls=%llu CABAC_estBit_calls/CTU=%.2f RMD_calls=%llu RMD_calls/CTU=%.2f max_RMD_calls/CTU=%llu SATD_samples=%llu SATD_samples/CTU=%.2f max_SATD_samples/CTU=%llu TU_samples=%llu TU_samples/CTU=%.2f max_TU_samples/CTU=%llu TU_4x4=%llu TU_8x8=%llu TU_16x16=%llu TU_32x32=%llu max_TU_4x4/CTU=%llu max_TU_8x8/CTU=%llu max_TU_16x16/CTU=%llu max_TU_32x32/CTU=%llu RMD_cands/PU=%.2f max_RMD_cands/PU=%llu Stage1_SATD/CTU=%.2f max_Stage1_SATD/CTU=%llu Late_SATD/CTU=%.2f max_Late_SATD/CTU=%llu Pre_PUs/CTU=%.2f Used_PUs/CTU=%.2f Wasted_SATD/CTU=%.2f MPM0_miss_pct=%.2f CABAC_ctx_bins/CTU=%.2f max_CABAC_ctx_bins/CTU=%llu CABAC_ep_bins/CTU=%.2f max_CABAC_ep_bins/CTU=%llu CABAC_trm_bins/CTU=%.2f CABAC_bins/CTU=%.2f max_CABAC_bins/CTU=%llu CABAC_bytes/CTU=%.2f max_CABAC_bytes/CTU=%llu Tiles=%u Tile_TU_imbalance=%.3f Tile_SATD_imbalance=%.3f Tile_bins_imbalance=%.3f Chroma_SAD/CTU=%.2f max_Chroma_SAD/CTU=%llu\n",
                static_cast<unsigned long long>(bc.ctuCalls),
                static_cast<unsigned long long>(bc.tuCalls),
                static_cast<double>(bc.tuCalls) / ctus,
                static_cast<unsigned long long>(bc.maxTuCallsPerCtu),
                static_cast<unsigned long long>(bc.rdoqCalls),
                static_cast<double>(bc.rdoqCalls) / ctus,
                static_cast<unsigned long long>(bc.cabacEstCalls),
                static_cast<double>(bc.cabacEstCalls) / ctus,
                static_cast<unsigned long long>(bc.cabacEstBitCalls),
                static_cast<double>(bc.cabacEstBitCalls) / ctus,
                static_cast<unsigned long long>(bc.rmdCalls),
                static_cast<double>(bc.rmdCalls) / ctus,
                static_cast<unsigned long long>(bc.maxRmdCallsPerCtu),
                static_cast<unsigned long long>(bc.satdSamples),
                static_cast<double>(bc.satdSamples) / ctus,
                static_cast<unsigned long long>(bc.maxSatdSamplesPerCtu),
                static_cast<unsigned long long>(bc.tuSamples),
                static_cast<double>(bc.tuSamples) / ctus,
                static_cast<unsigned long long>(bc.maxTuSamplesPerCtu),
                static_cast<unsigned long long>(bc.tuCountBySize[0]),
                static_cast<unsigned long long>(bc.tuCountBySize[1]),
                static_cast<unsigned long long>(bc.tuCountBySize[2]),
                static_cast<unsigned long long>(bc.tuCountBySize[3]),
                static_cast<unsigned long long>(bc.maxTuCountBySizePerCtu[0]),
                static_cast<unsigned long long>(bc.maxTuCountBySizePerCtu[1]),
                static_cast<unsigned long long>(bc.maxTuCountBySizePerCtu[2]),
                static_cast<unsigned long long>(bc.maxTuCountBySizePerCtu[3]),
                static_cast<double>(bc.rmdCandidateCount) / rmds,
                static_cast<unsigned long long>(bc.maxRmdCandidatesPerPu),
                static_cast<double>(bc.stage1SatdSamples) / ctus,
                static_cast<unsigned long long>(bc.maxStage1SatdSamplesPerCtu),
                static_cast<double>(bc.lateSatdSamples) / ctus,
                static_cast<unsigned long long>(bc.maxLateSatdSamplesPerCtu),
                static_cast<double>(bc.preAnalysisPus) / ctus,
                static_cast<double>(bc.usedPreAnalysisPus) / ctus,
                static_cast<double>(bc.wastedSatdSamples) / ctus,
                mpm0Miss,
                static_cast<double>(bc.cabacCtxBins) / ctus,
                static_cast<unsigned long long>(bc.maxCabacCtxBinsPerCtu),
                static_cast<double>(bc.cabacEpBins) / ctus,
                static_cast<unsigned long long>(bc.maxCabacEpBinsPerCtu),
                static_cast<double>(bc.cabacTrmBins) / ctus,
                static_cast<double>(totalCabacBins) / ctus,
                static_cast<unsigned long long>(bc.maxCabacBinsPerCtu),
                static_cast<double>(bc.cabacBytes) / ctus,
                static_cast<unsigned long long>(bc.maxCabacBytesPerCtu),
                bc.numTiles,
                tileTuImb,
                tileSatdImb,
                tileBinsImb,
                static_cast<double>(bc.chromaSadSamples) / ctus,
                static_cast<unsigned long long>(bc.maxChromaSadSamplesPerCtu));
  }
#endif
  return 0;
}
