/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "TestCommon.h"

namespace
{
#ifdef EDABK_ENABLE_BENCH_COUNTERS
void testBenchCountersExactGeometry()
{
  auto runAndCapture = [](const EncCfg& cfg) -> BenchCounters
  {
    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    const Int        w  = cfg.sourceWidth;
    const Int        h  = cfg.sourceHeight;
    const UInt       cw = static_cast<UInt>(w) >> 1;
    const UInt       ch = static_cast<UInt>(h) >> 1;
    std::vector<Pel> yBuf(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<Pel> uBuf(static_cast<size_t>(cw) * ch, Pel(112));
    std::vector<Pel> vBuf(static_cast<size_t>(cw) * ch, Pel(148));
    for (Int y = 0; y < h; ++y)
    {
      for (Int x = 0; x < w; ++x)
      {
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<Pel>(((((x >> 3) ^ (y >> 3)) & 1) ? 210 : 30) + ((x * 3 + y * 5) & 15));
      }
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };

    BenchCounters::instance().reset();
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    const BenchCounters snapshot = BenchCounters::instance();
    enc.destroy();
    return snapshot;
  };

  auto checkTuIdentities = [](const BenchCounters& bc)
  {
    const uint64_t bucketSum =
      bc.tuCountBySize[0] + bc.tuCountBySize[1] + bc.tuCountBySize[2] + bc.tuCountBySize[3];
    const uint64_t areaSum =
      bc.tuCountBySize[0] * 16ull + bc.tuCountBySize[1] * 64ull +
      bc.tuCountBySize[2] * 256ull + bc.tuCountBySize[3] * 1024ull;
    TEST_CHECK(bc.tuCalls == bucketSum);
    TEST_CHECK(bc.tuSamples == areaSum);
  };

  // Case 1: Single full 64x64 CTU in --mode=fast Full35 (exact closed-form RMD/SATD/TU counts).
  {
    EncCfg cfg;
    cfg.mode                    = EncMode::Fast;
    cfg.fastRmdMode             = FastRmdMode::Full35;
    cfg.sourceWidth             = 64;
    cfg.sourceHeight            = 64;
    cfg.framesToBeEncoded       = 1;
    cfg.qp                      = 22;
    cfg.maxPartitionDepth       = 1;
    cfg.quadtreeTULog2MinSize   = 2;
    cfg.quadtreeTULog2MaxSize   = 5;
    cfg.useTransformSkip        = false;
    cfg.useSAO                  = false;

    const BenchCounters bc = runAndCapture(cfg);
    TEST_CHECK(bc.ctuCalls == 1u);
    TEST_CHECK(bc.rmdCalls == 5u);
    TEST_CHECK(bc.maxRmdCallsPerCtu == 5u);
    TEST_CHECK(bc.satdSamples == 286720ull); // 1*(35*64*64) + 4*(35*32*32)
    TEST_CHECK(bc.maxSatdSamplesPerCtu == 286720ull);
#ifdef EDABK_RMD_RECON_REF
    constexpr uint32_t expectedChromaTu16 = 16u * static_cast<uint32_t>(IntraRdoSearch::kChromaSadKeepCount);
    constexpr uint64_t expectedChromaSad  = 16384ull; // 4 modes * 2 chroma * (1*32*32 + 4*16*16)
#else
    constexpr uint32_t expectedChromaTu16 = 80u;
    constexpr uint64_t expectedChromaSad  = 0ull;
#endif
    TEST_CHECK(bc.tuCountBySize[0] == 0u && bc.tuCountBySize[1] == 0u &&
               bc.tuCountBySize[2] == expectedChromaTu16 && bc.tuCountBySize[3] == 16u);
    TEST_CHECK(bc.maxTuCountBySizePerCtu[2] == expectedChromaTu16 && bc.maxTuCountBySizePerCtu[3] == 16u);
    TEST_CHECK(bc.maxTuCallsPerCtu == 16u + expectedChromaTu16);
    TEST_CHECK(bc.maxTuSamplesPerCtu == 16384ull + static_cast<uint64_t>(expectedChromaTu16) * 256ull);
    TEST_CHECK(bc.chromaSadSamples == expectedChromaSad && bc.maxChromaSadSamplesPerCtu == expectedChromaSad);
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    checkTuIdentities(bc);
  }

  // Case 2: Clipped boundary CTUs (80x80, MaxPartitionDepth=3, tuLog2Max=4 => 0 32x32 TUs).
  {
    EncCfg cfg;
    cfg.mode                  = EncMode::Fast;
    cfg.sourceWidth           = 80;
    cfg.sourceHeight          = 80;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = 22;
    cfg.maxPartitionDepth     = 3;
    cfg.quadtreeTULog2MinSize = 2;
    cfg.quadtreeTULog2MaxSize = 4;
    cfg.useSAO                = false;

    const BenchCounters bc = runAndCapture(cfg);
    TEST_CHECK(bc.ctuCalls == 4u);
    TEST_CHECK(bc.rmdCalls > 0u && bc.maxRmdCallsPerCtu > 0u && bc.maxRmdCallsPerCtu <= bc.rmdCalls);
    TEST_CHECK(bc.satdSamples > 0u && bc.maxSatdSamplesPerCtu > 0u && bc.maxSatdSamplesPerCtu <= bc.satdSamples);
    TEST_CHECK(bc.tuCalls > 0u && bc.tuCountBySize[3] == 0u);
    TEST_CHECK(bc.maxTuCountBySizePerCtu[3] == 0u);
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    checkTuIdentities(bc);
  }

  // Case 3: --mode=exact RMD/SATD/TU counters parity check (64x64, MaxPartitionDepth=1).
  {
    EncCfg cfg;
    cfg.mode                  = EncMode::Exact;
    cfg.sourceWidth           = 64;
    cfg.sourceHeight          = 64;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = 22;
    cfg.maxPartitionDepth     = 1;
    cfg.quadtreeTULog2MinSize = 2;
    cfg.quadtreeTULog2MaxSize = 5;
    cfg.useTransformSkip      = false;
    cfg.useSAO                = false;

    const BenchCounters bc = runAndCapture(cfg);
    TEST_CHECK(bc.ctuCalls == 1u);
    TEST_CHECK(bc.rmdCalls == 5u);
    TEST_CHECK(bc.satdSamples == 286720ull);
    TEST_CHECK(bc.tuCalls > 0u && bc.cabacEstCalls > 0u);
    checkTuIdentities(bc);
  }

  // Case 4: Default-config worst-case CTU bound at QP=0 with deterministic white noise (Full35 baseline)
  // (MaxPartitionDepth=4, tuLog2Min=2, tuLog2Max=5, TransformSkip=1, TransformSkipFast=1).
  {
    EncCfg cfg;
    cfg.mode                  = EncMode::Fast;
    cfg.fastRmdMode           = FastRmdMode::Full35;
    cfg.sourceWidth           = 64;
    cfg.sourceHeight          = 64;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = 0;
    cfg.maxPartitionDepth     = 4;
    cfg.quadtreeTULog2MinSize = 2;
    cfg.quadtreeTULog2MaxSize = 5;
    cfg.useTransformSkip      = true;
    cfg.useTransformSkipFast  = true;
    cfg.useSAO                = false;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    std::vector<Pel> yBuf(64u * 64u);
    std::vector<Pel> uBuf(32u * 32u);
    std::vector<Pel> vBuf(32u * 32u);
    uint32_t         state = 1u;
    auto             nextByte = [&state]() -> Pel
    {
      return nextXorShiftByte(state);
    };
    for (Pel& p : yBuf) { p = nextByte(); }
    for (Pel& p : uBuf) { p = nextByte(); }
    for (Pel& p : vBuf) { p = nextByte(); }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), 64, 64u, 64u),
      CPelBuf(uBuf.data(), 32, 32u, 32u),
      CPelBuf(vBuf.data(), 32, 32u, 32u),
    };

    BenchCounters::instance().reset();
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    const BenchCounters bc = BenchCounters::instance();
    enc.destroy();

    TEST_CHECK(bc.ctuCalls == 1u);
    TEST_CHECK(bc.rmdCalls == 341u && bc.maxRmdCallsPerCtu == 341u);
    TEST_CHECK(bc.satdSamples == 716800ull && bc.maxSatdSamplesPerCtu == 716800ull);
    TEST_CHECK(bc.tuCountBySize[3] == 16u);
#ifdef EDABK_RMD_RECON_REF
    constexpr uint32_t expectedTu16      = 32u + 16u * static_cast<uint32_t>(IntraRdoSearch::kChromaSadKeepCount);
    constexpr uint32_t expectedTu8       = 192u + 32u * static_cast<uint32_t>(IntraRdoSearch::kChromaSadKeepCount);
    constexpr uint64_t expectedChromaSad = 24576ull; // 4 modes * 2 chroma * (1*32*32 + 4*16*16 + 16*8*8)
#else
    constexpr uint32_t expectedTu16      = 112u;
    constexpr uint32_t expectedTu8       = 352u;
    constexpr uint64_t expectedChromaSad = 0ull;
#endif
    TEST_CHECK(bc.tuCountBySize[2] == expectedTu16);
    TEST_CHECK(bc.tuCountBySize[1] == expectedTu8);
    TEST_CHECK(bc.chromaSadSamples == expectedChromaSad && bc.maxChromaSadSamplesPerCtu == expectedChromaSad);
    TEST_CHECK(bc.tuCountBySize[0] <= 1536u);
    TEST_CHECK(bc.tuCalls <= 2016u && bc.maxTuCallsPerCtu <= 2016u);
    TEST_CHECK(bc.tuSamples <= 92160ull && bc.maxTuSamplesPerCtu <= 92160ull);
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    TEST_CHECK(bc.maxRmdCandidatesPerPu == 35u);
    checkTuIdentities(bc);
  }

  // Case 4b: Same 64x64 QP=0 white-noise worst-case with default Gradient10 RMD (<= 10 modes/PU, <= 204,800 SATD/CTU).
  {
    EncCfg cfg;
    cfg.mode                  = EncMode::Fast;
    cfg.sourceWidth           = 64;
    cfg.sourceHeight          = 64;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = 0;
    cfg.maxPartitionDepth     = 4;
    cfg.quadtreeTULog2MinSize = 2;
    cfg.quadtreeTULog2MaxSize = 5;
    cfg.useTransformSkip      = true;
    cfg.useTransformSkipFast  = true;
    cfg.useSAO                = false;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    std::vector<Pel> yBuf(64u * 64u);
    std::vector<Pel> uBuf(32u * 32u);
    std::vector<Pel> vBuf(32u * 32u);
    uint32_t         state    = 1u;
    auto             nextByte = [&state]() -> Pel
    {
      return nextXorShiftByte(state);
    };
    for (Pel& p : yBuf) { p = nextByte(); }
    for (Pel& p : uBuf) { p = nextByte(); }
    for (Pel& p : vBuf) { p = nextByte(); }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), 64, 64u, 64u),
      CPelBuf(uBuf.data(), 32, 32u, 32u),
      CPelBuf(vBuf.data(), 32, 32u, 32u),
    };

    BenchCounters::instance().reset();
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    const BenchCounters bc = BenchCounters::instance();
    enc.destroy();

    TEST_CHECK(bc.ctuCalls == 1u);
    TEST_CHECK(bc.rmdCalls == 341u && bc.maxRmdCallsPerCtu == 341u);
    TEST_CHECK(bc.maxRmdCandidatesPerPu > 0u && bc.maxRmdCandidatesPerPu <= 10u);
#ifdef EDABK_RMD_RECON_REF
    TEST_CHECK(bc.stage1SatdSamples == 0u && bc.lateSatdSamples >= 7u * 5u * 4096u);
#else
    TEST_CHECK(bc.stage1SatdSamples == 7u * 5u * 4096u);
#endif
    TEST_CHECK(bc.satdSamples == bc.stage1SatdSamples + bc.lateSatdSamples);
    TEST_CHECK(bc.maxSatdSamplesPerCtu <= 10u * 5u * 4096u);
    TEST_CHECK(bc.tuCalls <= 2016u && bc.maxTuCallsPerCtu <= 2016u);
    TEST_CHECK(bc.tuSamples <= 92160ull && bc.maxTuSamplesPerCtu <= 92160ull);
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    checkTuIdentities(bc);
  }

  // Case 5: True non-multiple-of-8 conformance window padding (130x98 -> 136x104, 66x66 -> 72x72).
  auto runPaddedCase = [&](Int srcW, Int srcH, Int encW, Int encH, UInt expectedCtus)
  {
    EncCfg cfg;
    cfg.mode              = EncMode::Fast;
    cfg.sourceWidth       = encW;
    cfg.sourceHeight      = encH;
    cfg.confWinRight      = encW - srcW;
    cfg.confWinBottom     = encH - srcH;
    cfg.framesToBeEncoded = 1;
    cfg.qp                = 27;
    cfg.useSAO            = true;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    const UInt       srcCw = static_cast<UInt>(srcW) >> 1;
    const UInt       srcCh = static_cast<UInt>(srcH) >> 1;
    std::vector<Pel> yBuf(static_cast<size_t>(srcW) * static_cast<size_t>(srcH));
    std::vector<Pel> uBuf(static_cast<size_t>(srcCw) * srcCh, Pel(116));
    std::vector<Pel> vBuf(static_cast<size_t>(srcCw) * srcCh, Pel(144));
    for (Int y = 0; y < srcH; ++y)
    {
      for (Int x = 0; x < srcW; ++x)
      {
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(srcW) + static_cast<size_t>(x)] =
          static_cast<Pel>(((x * 9 + y * 5) ^ ((x >> 2) * 31)) & 0xFF);
      }
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(srcW), static_cast<UInt>(srcW), static_cast<UInt>(srcH)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(srcCw), srcCw, srcCh),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(srcCw), srcCw, srcCh),
    };

    BenchCounters::instance().reset();
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    const BenchCounters bc = BenchCounters::instance();
    enc.destroy();

    TEST_CHECK(!au.empty() && stats.bits > 0u);
    TEST_CHECK(bc.ctuCalls == expectedCtus);
    TEST_CHECK(bc.rmdCalls > 0u && bc.satdSamples > 0u && bc.tuCalls > 0u);
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    checkTuIdentities(bc);
  };

  runPaddedCase(130, 98, 136, 104, 6u);
  runPaddedCase(66, 66, 72, 72, 4u);
}

void testBenchCountersCabacAndTileImbalance()
{
  auto makeAsymmetricBuffers = [](Int w, Int h, std::vector<Pel>& yBuf, std::vector<Pel>& uBuf, std::vector<Pel>& vBuf)
  {
    const UInt cw = static_cast<UInt>(w) >> 1;
    const UInt ch = static_cast<UInt>(h) >> 1;
    yBuf.assign(static_cast<size_t>(w) * static_cast<size_t>(h), Pel(128));
    uBuf.assign(static_cast<size_t>(cw) * ch, Pel(128));
    vBuf.assign(static_cast<size_t>(cw) * ch, Pel(128));
    // Left half flat (Pel(128)), right half high-frequency checkerboard/gradient noise.
    uint32_t rng = 0x12345678u;
    for (Int y = 0; y < h; ++y)
    {
      for (Int x = w / 2; x < w; ++x)
      {
        rng = rng * 1664525u + 1013904223u;
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<Pel>((((x + y) & 1) ? 200 : 50) + static_cast<Int>((rng >> 27) & 31u) - 16);
      }
    }
  };

  auto runAndCheck = [&](EncMode mode, Int w, Int h, Int qp, Int numTileColsMinus1, bool lfCrossTile, Int sliceMode, Int sliceArg, bool whiteNoise, bool asymmetric) -> BenchCounters
  {
    EncCfg cfg;
    cfg.mode                    = mode;
    cfg.sourceWidth             = w;
    cfg.sourceHeight            = h;
    cfg.framesToBeEncoded       = 1;
    cfg.qp                      = qp;
    cfg.numTileColumnsMinus1    = numTileColsMinus1;
    cfg.tileUniformSpacing      = (numTileColsMinus1 > 0);
    cfg.lfCrossTileBoundaryFlag = lfCrossTile;
    cfg.sliceMode               = sliceMode;
    cfg.sliceArgument           = sliceArg;
    cfg.lfCrossSliceBoundaryFlag = lfCrossTile;
    cfg.useSAO                  = false;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    const UInt       cw = static_cast<UInt>(w) >> 1;
    const UInt       ch = static_cast<UInt>(h) >> 1;
    std::vector<Pel> yBuf, uBuf, vBuf;
    if (whiteNoise)
    {
      yBuf.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
      uBuf.resize(static_cast<size_t>(cw) * ch);
      vBuf.resize(static_cast<size_t>(cw) * ch);
      uint32_t rng = 0xDEADBEEFu;
      auto nextPel = [&]() -> Pel { rng = rng * 1664525u + 1013904223u; return static_cast<Pel>((rng >> 24) & 0xFFu); };
      for (Pel& p : yBuf) p = nextPel();
      for (Pel& p : uBuf) p = nextPel();
      for (Pel& p : vBuf) p = nextPel();
    }
    else if (asymmetric)
    {
      makeAsymmetricBuffers(w, h, yBuf, uBuf, vBuf);
    }

    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };

    BenchCounters::instance().reset();
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    const BenchCounters bc = BenchCounters::instance();
    enc.destroy();

    const uint64_t expectedTrmBins =
      bc.ctuCalls + ((numTileColsMinus1 > 0 && sliceMode == 0) ? static_cast<uint64_t>(numTileColsMinus1) : 0ull);
    const uint64_t totalBins = bc.cabacCtxBins + bc.cabacEpBins + bc.cabacTrmBins;
    TEST_CHECK(bc.cabacCtxBins > 0u);
    TEST_CHECK(bc.cabacEpBins > 0u);
    TEST_CHECK(bc.cabacTrmBins == expectedTrmBins);
    TEST_CHECK(bc.maxCabacBinsPerCtu >= bc.maxCabacCtxBinsPerCtu);
    TEST_CHECK(bc.maxCabacBinsPerCtu <= totalBins);
    TEST_CHECK(bc.cabacBytes > 0u && bc.maxCabacBytesPerCtu > 0u);
    return bc;
  };

  // Fast 1x1, 2x1-lf0, 2x1-lf0-s3 on asymmetric 512x256 frame.
  {
    const BenchCounters bc1 = runAndCheck(EncMode::Fast, 512, 256, 27, 0, true, 0, 0, false, true);
    TEST_CHECK(bc1.numTiles == 1u);
    TEST_CHECK(bc1.tileCtuCount[0] == bc1.ctuCalls);
    TEST_CHECK(bc1.tileTuCalls[0] == bc1.tuCalls);
    TEST_CHECK(bc1.tileSatdSamples[0] == bc1.satdSamples);
    TEST_CHECK(bc1.tileCabacBins[0] == bc1.cabacCtxBins + bc1.cabacEpBins + bc1.cabacTrmBins);
  }
  for (int sliceMode : { 0, 3 })
  {
    const BenchCounters bc2 = runAndCheck(EncMode::Fast, 512, 256, 27, 1, false, sliceMode, (sliceMode == 3 ? 1 : 0), false, true);
    TEST_CHECK(bc2.numTiles == 2u);
    TEST_CHECK(bc2.tileCtuCount[0] + bc2.tileCtuCount[1] == bc2.ctuCalls);
    TEST_CHECK(bc2.tileTuCalls[0] + bc2.tileTuCalls[1] == bc2.tuCalls);
    TEST_CHECK(bc2.tileSatdSamples[0] + bc2.tileSatdSamples[1] == bc2.satdSamples);
    TEST_CHECK(bc2.tileCabacBins[0] + bc2.tileCabacBins[1] == bc2.cabacCtxBins + bc2.cabacEpBins + bc2.cabacTrmBins);
    // Right tile is noisy while left tile is flat => strictly imbalanced TU & CABAC bins.
    TEST_CHECK(bc2.tileTuCalls[1] > bc2.tileTuCalls[0]);
    TEST_CHECK(bc2.tileCabacBins[1] > bc2.tileCabacBins[0]);
  }
  // Exact 1x1 must not pollute real CABAC bin counters with RDO BitEstimator calls.
  {
    const BenchCounters bcE = runAndCheck(EncMode::Exact, 512, 256, 27, 0, true, 0, 0, false, true);
    TEST_CHECK(bcE.cabacEstCalls > 0u);
    TEST_CHECK(bcE.cabacTrmBins == bcE.ctuCalls);
    TEST_CHECK(bcE.tileCabacBins[0] == bcE.cabacCtxBins + bcE.cabacEpBins + bcE.cabacTrmBins);
  }
  // QP=0 white noise 64x64 worst-case bin & byte check.
  {
    const BenchCounters bcW = runAndCheck(EncMode::Fast, 64, 64, 0, 0, true, 0, 0, true, false);
    TEST_CHECK(bcW.maxCabacBinsPerCtu <= FlatEncCu::kMaxBinsPerCtu);
    TEST_CHECK(bcW.maxCabacBytesPerCtu <= CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit);
  }
  // Verify >64-tile tracking truncation flag without OOB access.
  {
    BenchCounters::instance().reset();
    BenchCounters::instance().beginFrame(80u);
    TEST_CHECK(BenchCounters::instance().tileTrackingTruncated);
    TEST_CHECK(BenchCounters::instance().numTiles == BenchCounters::kMaxTrackedTiles);
    BenchCounters::instance().beginFrame(4u);
    TEST_CHECK(!BenchCounters::instance().tileTrackingTruncated);
    TEST_CHECK(BenchCounters::instance().numTiles == 4u);
  }
}
#endif

void testFastRmdGradientEdgeCases()
{
  auto checkAngularList = [](const UInt* ang, Int count, Int maxAng)
  {
    TEST_CHECK(count > 0 && count <= maxAng);
    bool seen[35]{};
    for (Int i = 0; i < count; ++i)
    {
      TEST_CHECK(ang[i] >= 2u && ang[i] < 35u);
      TEST_CHECK(!seen[ang[i]]);
      seen[ang[i]] = true;
    }
  };
  auto containsMode = [](const UInt* ang, Int count, UInt target) -> bool
  {
    for (Int i = 0; i < count; ++i)
    {
      if (ang[i] == target) return true;
    }
    return false;
  };

  const Int maxAng = static_cast<Int>(IntraPreAnalysis::kMaxGradientAngularCandidates);
  std::array<int16_t, IntraPreAnalysis::kCtuLumaPels> ex{};
  std::array<int16_t, IntraPreAnalysis::kCtuLumaPels> ey{};
  const Area pu16(0, 0, 16u, 16u);
  UInt       ang[35]{};

  // 1. Flat block (totalMag == 0) -> deterministic fallback modes, no duplicates.
  {
    ex.fill(0);
    ey.fill(0);
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(n == maxAng);
    TEST_CHECK(containsMode(ang, n, 10u) && containsMode(ang, n, 26u));
  }

  // 2. Pure vertical edge (Gx != 0, Gy == 0) -> dominant mode 26 (VER).
  {
    ex.fill(120);
    ey.fill(0);
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 26u);
  }

  // 3. Pure horizontal edge (Gx == 0, Gy != 0) -> dominant mode 10 (HOR).
  {
    ex.fill(0);
    ey.fill(-120);
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 10u);
  }

  // 4. Diagonal "\" (opposite sign, |ex| == |ey|) -> dominant mode 18.
  {
    ex.fill(100);
    ey.fill(-100);
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 18u);
  }

  // 5. Diagonal "/" (same sign, |ex| == |ey|) -> emits both 34 and 2 (ring bin 0).
  {
    ex.fill(-100);
    ey.fill(-100);
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(containsMode(ang, n, 34u) && containsMode(ang, n, 2u));
  }

  // 6. Extreme int16_t magnitudes (incl. INT16_MIN) & clipped PU area (no overflow/UB, valid unique output).
  {
    const Area clippedPu(60, 60, 8u, 8u);
    ex.fill(32767);
    ey.fill(-32767);
    Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, clippedPu, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(containsMode(ang, n, 18u));

    ex.fill(INT16_MIN);
    ey.fill(INT16_MIN);
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(containsMode(ang, n, 34u) && containsMode(ang, n, 2u));

    ex.fill(INT16_MIN);
    ey.fill(0);
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 26u);

    ex.fill(INT16_MIN);
    ey.fill(32767);
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
  }

  // 6b. Deterministic tie-breaking (strict > keeps lowest ring bin).
  {
    ex.fill(0);
    ey.fill(0);
    ex[0] = 0;
    ey[0] = 100; // mode 10 -> bin 8
    ex[1] = 100;
    ey[1] = 0;   // mode 26 -> bin 24
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 10u && containsMode(ang, n, 26u));
  }

  // 6c. Circular smoothing across ring boundary 31 <-> 0 (bin 0 ties bins 31 & 1 and wins first).
  {
    ex.fill(0);
    ey.fill(0);
    ex[0] = 64;
    ey[0] = 50; // sameSign, 50*64 in [47*64, 58*64) -> mode 33 -> bin 31, mag=114
    ex[1] = 50;
    ey[1] = 64; // sameSign -> mode 3 -> bin 1, mag=114
    const Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(n >= 2 && ang[0] == 34u && ang[1] == 2u);
  }

  // 6d. Exact kAngleMid64 boundary transitions (first and last thresholds).
  {
    ex.fill(64);
    ey.fill(1); // 1*64 < 2*64 -> angIdx=0 -> mode 26
    Int n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 26u);

    ex.fill(64);
    ey.fill(2); // 2*64 !< 2*64 -> angIdx=1 -> mode 27 (sameSign)
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 27u);

    ex.fill(64);
    ey.fill(-2); // angIdx=1 -> mode 25 (opposite sign)
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 25u);

    ex.fill(64);
    ey.fill(57); // 57*64 < 58*64 -> angIdx=7 -> mode 33
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(ang[0] == 33u);

    ex.fill(64);
    ey.fill(58); // 58*64 !< 58*64 -> angIdx=8 -> mode 34 (bin 0 -> 34 & 2)
    n = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    checkAngularList(ang, n, maxAng);
    TEST_CHECK(n >= 2 && ang[0] == 34u && ang[1] == 2u);
  }

  // 6e. Direct MPM quota assertions for Gradient10 (no duplicates, 7..10 candidates, >= Top-K, no angular backfill).
  {
    auto verifyCandidateList = [](const UInt* cands, Int count)
    {
      TEST_CHECK(count >= 7 && count <= static_cast<Int>(IntraRdoSearch::kMaxGradientRmdCandidates));
      TEST_CHECK(count >= 3); // Always enough candidates for Top-K (K=3 at 8x8, K=2 otherwise).
      bool seen[35]{};
      for (Int i = 0; i < count; ++i)
      {
        TEST_CHECK(cands[i] < 35u);
        TEST_CHECK(!seen[cands[i]]);
        seen[cands[i]] = true;
      }
    };
    auto findNovelModes = [](const UInt* ang, Int angCount, UInt outNovel[3])
    {
      bool inBase[35]{};
      inBase[0] = true;
      inBase[1] = true;
      for (Int i = 0; i < angCount; ++i)
      {
        inBase[ang[i]] = true;
      }
      Int found = 0;
      for (UInt m = 2u; m < 35u && found < 3; ++m)
      {
        if (!inBase[m])
        {
          outNovel[found++] = m;
        }
      }
      TEST_CHECK(found == 3);
    };

    ex.fill(120);
    ey.fill(0);
    const Int angCount = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    TEST_CHECK(angCount == maxAng);
    std::array<uint8_t, IntraPreAnalysis::kPreAnalysisAngModes> angles{};
    std::copy_n(ang, angles.size(), angles.begin());
    UInt novel[3]{};
    findNovelModes(ang, angCount, novel);

    UInt cands[IntraRdoSearch::kMaxGradientRmdCandidates]{};
    auto checkBasePrefix = [&](Int count)
    {
      TEST_CHECK(count >= 7);
      TEST_CHECK(cands[0] == 0u && cands[1] == 1u);
      for (Int i = 0; i < maxAng; ++i)
      {
        TEST_CHECK(cands[2 + i] == ang[i]);
      }
    };

    // All 3 MPMs overlap Planar/DC/angular -> exactly 7, no angular backfill.
    const Int mpmAllBase[NUM_MOST_PROBABLE_MODES] = { 0, 1, static_cast<Int>(ang[0]) };
    Int       n                                   = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmAllBase, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 7);
    checkBasePrefix(n);

    // All 3 MPMs overlap angular modes -> exactly 7, no angular backfill.
    const Int mpmAllAng[NUM_MOST_PROBABLE_MODES] = { static_cast<Int>(ang[0]), static_cast<Int>(ang[1]), static_cast<Int>(ang[2]) };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmAllAng, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 7);
    checkBasePrefix(n);

    // Partial overlaps and duplicate MPM entries.
    const Int mpmPlanarDcNovel[NUM_MOST_PROBABLE_MODES] = { 0, 1, static_cast<Int>(novel[0]) };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmPlanarDcNovel, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 8 && cands[7] == novel[0]);
    checkBasePrefix(n);

    const Int mpmAngTwoNovel[NUM_MOST_PROBABLE_MODES] = { static_cast<Int>(ang[0]), static_cast<Int>(novel[0]), static_cast<Int>(novel[1]) };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmAngTwoNovel, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 9 && cands[7] == novel[0] && cands[8] == novel[1]);
    checkBasePrefix(n);

    const Int mpmDupBase[NUM_MOST_PROBABLE_MODES] = { 0, 0, 1 };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmDupBase, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 7);
    checkBasePrefix(n);

    const Int mpmDupNovel[NUM_MOST_PROBABLE_MODES] = { static_cast<Int>(novel[0]), static_cast<Int>(novel[0]), static_cast<Int>(ang[1]) };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmDupNovel, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 8 && cands[7] == novel[0]);
    checkBasePrefix(n);

    // Disjoint MPMs -> exactly 10, exact order {0, 1, ang[0..4], novel[0..2]}.
    const Int mpmAllNovel[NUM_MOST_PROBABLE_MODES] = { static_cast<Int>(novel[0]), static_cast<Int>(novel[1]), static_cast<Int>(novel[2]) };
    n = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmAllNovel, cands);
    verifyCandidateList(cands, n);
    TEST_CHECK(n == 10 && cands[7] == novel[0] && cands[8] == novel[1] && cands[9] == novel[2]);
    checkBasePrefix(n);

    // Flat block (totalMag == 0): identical angular prefix [2..6] regardless of MPMs.
    ex.fill(0);
    ey.fill(0);
    const Int flatAngCount = IntraPreAnalysis::selectGradientAngularModes(ex.data(), ey.data(), 64u, 64u, pu16, maxAng, ang);
    TEST_CHECK(flatAngCount == maxAng);
    std::copy_n(ang, angles.size(), angles.begin());
    UInt flatNovel[3]{};
    findNovelModes(ang, flatAngCount, flatNovel);

    UInt      candsOverlap[IntraRdoSearch::kMaxGradientRmdCandidates]{};
    const Int mpmFlatOverlap[NUM_MOST_PROBABLE_MODES] = { 0, 1, static_cast<Int>(ang[0]) };
    const Int nOverlap = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmFlatOverlap, candsOverlap);
    verifyCandidateList(candsOverlap, nOverlap);
    TEST_CHECK(nOverlap == 7);

    UInt      candsDisjoint[IntraRdoSearch::kMaxGradientRmdCandidates]{};
    const Int mpmFlatDisjoint[NUM_MOST_PROBABLE_MODES] = { static_cast<Int>(flatNovel[0]), static_cast<Int>(flatNovel[1]), static_cast<Int>(flatNovel[2]) };
    const Int nDisjoint = IntraRdoSearch::buildGradientRmdCandidateList(angles, mpmFlatDisjoint, candsDisjoint);
    verifyCandidateList(candsDisjoint, nDisjoint);
    TEST_CHECK(nDisjoint == 10);
    TEST_CHECK(candsOverlap[0] == 0u && candsOverlap[1] == 1u && candsDisjoint[0] == 0u && candsDisjoint[1] == 1u);
    for (Int i = 0; i < maxAng; ++i)
    {
      TEST_CHECK(candsOverlap[2 + i] == ang[i] && candsDisjoint[2 + i] == ang[i]);
    }
  }

  // 7. Determinism & geometry/QP/tile/slice edge cases under default Fast (Gradient10).
  auto runEncode = [](Int srcW, Int srcH, Int encW, Int encH, Int qp, Int tileCols, Int sliceMode,
                      Int sliceArg, bool wpp, bool checkerboard, std::vector<uint8_t>& outBs,
                      std::vector<Pel>& outRecY)
  {
    EncCfg cfg;
    cfg.mode                    = EncMode::Fast;
    cfg.sourceWidth             = encW;
    cfg.sourceHeight            = encH;
    cfg.confWinRight            = encW - srcW;
    cfg.confWinBottom           = encH - srcH;
    cfg.framesToBeEncoded       = 1;
    cfg.qp                      = qp;
    cfg.useSAO                  = true;
    cfg.numTileColumnsMinus1    = tileCols;
    cfg.tileUniformSpacing      = (tileCols > 0);
    cfg.lfCrossTileBoundaryFlag = (tileCols == 0);
    cfg.waveFrontSynchro        = wpp;
    cfg.sliceMode               = sliceMode;
    cfg.sliceArgument           = sliceArg;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));

    const UInt       cw = static_cast<UInt>(srcW) >> 1;
    const UInt       ch = static_cast<UInt>(srcH) >> 1;
    std::vector<Pel> yBuf(static_cast<size_t>(srcW) * static_cast<size_t>(srcH));
    std::vector<Pel> uBuf(static_cast<size_t>(cw) * ch, Pel(120));
    std::vector<Pel> vBuf(static_cast<size_t>(cw) * ch, Pel(136));
    for (Int y = 0; y < srcH; ++y)
    {
      for (Int x = 0; x < srcW; ++x)
      {
        const Pel val = checkerboard
          ? (((x ^ y) & 1) ? Pel(255) : Pel(0))
          : static_cast<Pel>(((x * 7 + y * 13) ^ ((x >> 1) * 19)) & 0xFF);
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(srcW) + static_cast<size_t>(x)] = val;
      }
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(srcW), static_cast<UInt>(srcW), static_cast<UInt>(srcH)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };

    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    enc.destroy();

    outBs.clear();
    for (const auto& pkt : au)
    {
      outBs.insert(outBs.end(), pkt.nalUnitData.begin(), pkt.nalUnitData.end());
    }
    TEST_CHECK(!outBs.empty() && stats.bits > 0u);
    const CPelBuf ry = rec.recBuf(COMPONENT_Y);
    outRecY.assign(static_cast<size_t>(encW) * static_cast<size_t>(encH), 0);
    for (Int y = 0; y < encH; ++y)
    {
      std::memcpy(outRecY.data() + static_cast<size_t>(y) * static_cast<size_t>(encW),
                  ry.row(static_cast<UInt>(y)),
                  static_cast<size_t>(encW) * sizeof(Pel));
    }
  };

  std::vector<uint8_t> bsA, bsB;
  std::vector<Pel>     recA, recB;
  runEncode(66, 66, 72, 72, 0, 0, 0, 0, false, true, bsA, recA);
  runEncode(66, 66, 72, 72, 0, 0, 0, 0, false, true, bsB, recB);
  TEST_CHECK(bsA == bsB && recA == recB);

  runEncode(130, 98, 136, 104, 51, 0, 0, 0, false, false, bsA, recA);

  runEncode(512, 128, 512, 128, 27, 1, 0, 0, false, false, bsA, recA); // 2x1 Tiles
  runEncode(512, 128, 512, 128, 27, 1, 0, 0, false, false, bsB, recB);
  TEST_CHECK(bsA == bsB && recA == recB);

  runEncode(256, 128, 256, 128, 32, 0, 1, 2, false, false, bsA, recA); // SliceMode=1
  runEncode(256, 128, 256, 128, 32, 0, 1, 2, false, false, bsB, recB);
  TEST_CHECK(bsA == bsB && recA == recB);

  runEncode(256, 128, 256, 128, 32, 0, 0, 0, true, false, bsA, recA);  // WPP
  runEncode(256, 128, 256, 128, 32, 0, 0, 0, true, false, bsB, recB);
  TEST_CHECK(bsA == bsB && recA == recB);
}

void testPreAnalysisDecouplingAndGradientRmd()
{
  auto tablesEqual = [](const IntraPreAnalysis::CtuPreAnalysisTable& a, const IntraPreAnalysis::CtuPreAnalysisTable& b) -> bool
  {
    if (a.puFlags != b.puFlags || a.skipCuSplitByEdge != b.skipCuSplitByEdge)
    {
      return false;
    }
    for (uint32_t s = 0u; s < IntraPreAnalysis::kMaxPreAnalysisPus; ++s)
    {
#ifdef EDABK_RMD_RECON_REF
      if (a.isValid(s) && a.angModes[s] != b.angModes[s])
#else
      if (a.isValid(s) && (a.angModes[s] != b.angModes[s] || a.satd[s] != b.satd[s]))
#endif
      {
        return false;
      }
    }
    return true;
  };

  auto fillTexture = [](Int w, Int h, uint32_t seed, std::vector<Pel>& y, std::vector<Pel>& u, std::vector<Pel>& v)
  {
    const UInt cw = static_cast<UInt>(w) >> 1;
    const UInt ch = static_cast<UInt>(h) >> 1;
    y.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    u.resize(static_cast<size_t>(cw) * ch);
    v.resize(static_cast<size_t>(cw) * ch);
    uint32_t state = seed ? seed : 1u;
    auto     nextB = [&state]() -> Pel
    {
      return nextXorShiftByte(state);
    };
    for (Pel& p : y) { p = nextB(); }
    for (Pel& p : u) { p = static_cast<Pel>(112u + (nextB() & 31u)); }
    for (Pel& p : v) { p = static_cast<Pel>(128u + (nextB() & 31u)); }
  };

  // 1. Stage 1 independence: identical CTU original luma yields byte-exact identical pre-analysis table
  //    before and after another CTU, with no encoder, PCS or reconstruction in scope.
  {
    std::vector<Pel> y0, u0, v0;
    fillTexture(64, 64, 1337u, y0, u0, v0);
    std::vector<Pel> y1, u1, v1;
    fillTexture(128, 128, 9999u, y1, u1, v1);

    IntraPreAnalysis::CtuPreAnalysisCfg preCfg{};
    preCfg.ctuWidth              = 64u;
    preCfg.ctuHeight             = 64u;
    preCfg.clipW                 = 64u;
    preCfg.clipH                 = 64u;
    preCfg.maxDiff               = 3u;
    preCfg.quadtreeTULog2MinSize = 2u;
    preCfg.qp                    = 22;

    IntraPredictionScratch scratch;
    IntraPreAnalysis pre;
    pre.runCtuPreAnalysis(preCfg, y0.data(), 64, scratch);
    const IntraPreAnalysis::CtuPreAnalysisTable cleanTable = pre.preAnalysisTable();

    // All four 4x4 PUs at the CTU corner use original samples, including the clamped top-left.
    for (uint32_t y : { 0u, 4u })
    {
      for (uint32_t x : { 0u, 4u })
      {
        const auto slot = IntraPreAnalysis::CtuPreAnalysisTable::puSlotIndex(x, y, 4u);
        TEST_CHECK(cleanTable.isValid(slot));
#ifdef EDABK_RMD_RECON_REF
        TEST_CHECK(cleanTable.angModes[slot][0] > DC_IDX);
#else
        TEST_CHECK(cleanTable.satd[slot][DC_IDX] > 0u);
#endif
      }
    }

    // Reuse the same state for a different CTU, including a non-contiguous input stride.
    pre.runCtuPreAnalysis(preCfg, y1.data(), 128, scratch);
    TEST_CHECK(!tablesEqual(cleanTable, pre.preAnalysisTable()));
    pre.runCtuPreAnalysis(preCfg, y0.data(), 64, scratch);
    const IntraPreAnalysis::CtuPreAnalysisTable dirtyTable = pre.preAnalysisTable();
    TEST_CHECK(tablesEqual(cleanTable, dirtyTable));

    // Clipped CTU (40x32) independence check as well.
    preCfg.clipW = 40u;
    preCfg.clipH = 32u;
    IntraPreAnalysis cleanClip;
    cleanClip.runCtuPreAnalysis(preCfg, y0.data(), 64, scratch);
    // Poison padding and temporary prediction buffers. Only the clipped rectangle is input.
    for (uint32_t y = 0; y < 64; ++y)
    {
      for (uint32_t x = 0; x < 64; ++x)
      {
        if (x >= preCfg.clipW || y >= preCfg.clipH) y0[y * 64 + x] ^= 255;
      }
    }
    scratch.pred.fill(255);
    scratch.unfilteredRef.fill(255);
    scratch.filteredRef.fill(255);
    pre.runCtuPreAnalysis(preCfg, y0.data(), 64, scratch);
    TEST_CHECK(tablesEqual(cleanClip.preAnalysisTable(), pre.preAnalysisTable()));
    TEST_CHECK(!pre.preAnalysisTable().isValid(0u));
  }

  auto checkFrame = [&](const EncCfg& baseCfg, Int srcW, Int srcH, uint32_t seed)
  {
    EncLib      meta;
    std::string errMsg;
    TEST_CHECK(meta.init(baseCfg, &errMsg));

    std::vector<Pel> yBuf, uBuf, vBuf;
    fillTexture(srcW, srcH, seed, yBuf, uBuf, vBuf);
    const UInt cw = static_cast<UInt>(srcW) >> 1;
    const UInt ch = static_cast<UInt>(srcH) >> 1;
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(srcW), static_cast<UInt>(srcW), static_cast<UInt>(srcH)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };

    std::vector<NalUnitPacket> au;
    Picture                    rec;
    meta.encodePicture(0, org, au, rec);
    meta.destroy();

    TEST_CHECK(!au.empty());
    TEST_CHECK(rec.recBuf(COMPONENT_Y).width == static_cast<UInt>(baseCfg.sourceWidth));
  };

  auto baseFast = [](Int encW, Int encH, Int srcW, Int srcH, Int qp) -> EncCfg
  {
    EncCfg c;
    c.mode              = EncMode::Fast;
    c.sourceWidth       = encW;
    c.sourceHeight      = encH;
    c.confWinRight      = encW - srcW;
    c.confWinBottom     = encH - srcH;
    c.framesToBeEncoded = 1;
    c.qp                = qp;
    c.useSAO            = true;
    return c;
  };

  for (Int qp : { 0, 22, 32, 51 })
  {
    checkFrame(baseFast(128, 128, 128, 128, qp), 128, 128, static_cast<uint32_t>(100 + qp));
  }
  checkFrame(baseFast(64, 64, 64, 64, 0), 64, 64, 42u);
  checkFrame(baseFast(72, 72, 66, 66, 27), 66, 66, 77u);
  checkFrame(baseFast(136, 104, 130, 98, 22), 130, 98, 88u);

  // Uneven 2x1 Tiles (6 + 4 CTUs, HEVC-valid minTileWidth >= 4)
  {
    EncCfg c                  = baseFast(640, 128, 640, 128, 27);
    c.tileUniformSpacing      = false;
    c.numTileColumnsMinus1    = 1;
    c.tileColumnWidthArray    = { 6 };
    c.lfCrossTileBoundaryFlag = false;
    checkFrame(c, 640, 128, 123u);
  }
  // WPP
  {
    EncCfg c          = baseFast(256, 128, 256, 128, 22);
    c.waveFrontSynchro = true;
    checkFrame(c, 256, 128, 456u);
  }
  // Mid-row SliceMode=1
  {
    EncCfg c        = baseFast(256, 128, 256, 128, 32);
    c.sliceMode     = 1;
    c.sliceArgument = 2;
    checkFrame(c, 256, 128, 789u);
  }
  // Non-default CU/TU geometries (EncLib supports 64x64 CTU; tuLog2Min < log2(MinCUSize))
  {
    EncCfg c            = baseFast(128, 128, 128, 128, 22);
    c.maxPartitionDepth = 3;
    c.quadtreeTULog2MaxSize = 4;
    checkFrame(c, 128, 128, 321u);

    EncCfg c2            = baseFast(128, 128, 128, 128, 27);
    c2.maxPartitionDepth = 1;
    checkFrame(c2, 128, 128, 654u);

    EncCfg c3                = baseFast(128, 128, 128, 128, 22);
    c3.maxPartitionDepth     = 3;
    c3.quadtreeTULog2MinSize = 3;
    checkFrame(c3, 128, 128, 987u);
  }
}

void testSaoDivFreeRamShrinkAndDspRdCost()
{
  // 1. RAM shrink upper bounds
  TEST_CHECK(sizeof(EncSampleAdaptiveOffset::StreamingCompSaoStats) == 288u);
  TEST_CHECK(sizeof(EncSampleAdaptiveOffset::StreamingCtuSaoStats) == 864u);
  TEST_CHECK(sizeof(IntraRdoSearch) <= 102400u);
  TEST_CHECK(sizeof(FlatEncCu) <= 440000u);

  // 2. DSP48E2 27x18 (26u x 17u) invariants & chromaQpOffset weighted SSE accuracy
  for (Int qp = 0; qp <= 51; ++qp)
  {
    TEST_CHECK(FixedPointRdCost::kLambdaMant17[static_cast<size_t>(qp)] > 0u);
    TEST_CHECK(FixedPointRdCost::kLambdaMant17[static_cast<size_t>(qp)] <= FixedPointRdCost::kDspMaxUnsignedB);
    TEST_CHECK(FixedPointRdCost::kSqrtLambdaMant17[static_cast<size_t>(qp)] > 0u);
    TEST_CHECK(FixedPointRdCost::kSqrtLambdaMant17[static_cast<size_t>(qp)] <= FixedPointRdCost::kDspMaxUnsignedB);

    const uint64_t exactLam = FixedPointRdCost::lambdaQ16(qp);
    const uint64_t dspLam   = FixedPointRdCost::lambdaDspQ16(qp);
    const uint8_t  lamShift = FixedPointRdCost::kLambdaShift17[static_cast<size_t>(qp)];
    if (lamShift == 0u)
    {
      TEST_CHECK(dspLam == exactLam);
    }
    const uint64_t absDiff = (dspLam >= exactLam) ? (dspLam - exactLam) : (exactLam - dspLam);
    if (lamShift > 0u)
    {
      TEST_CHECK(absDiff <= (1ull << (lamShift - 1u)));
    }
    // Max relative error across QP 0..51 is 0.00042% (< 1 / 100000)
    TEST_CHECK(absDiff * 100000ull < exactLam);
    TEST_CHECK(FixedPointRdCost::mulLambdaQ16Dsp(1u, qp) == dspLam);
  }

  std::array<Pel, 64> origData{};
  std::array<Pel, 64> curData{};
  for (size_t i = 0; i < 64; ++i)
  {
    origData[i] = static_cast<Pel>((i * 29u + 11u) & 0xFFu);
    curData[i]  = static_cast<Pel>((i * 13u + 97u) & 0xFFu);
  }
  const CPelBuf  origBuf(origData.data(), 8, 8, 8);
  const CPelBuf  curBuf(curData.data(), 8, 8, 8);
  const uint64_t rawSse = RdCost::calcSsd(8, origBuf, curBuf);

  for (Int qp : { 0, 12, 22, 32, 37, 51 })
  {
    for (Int qpOff : { -12, -5, -1, 0, 3, 8, 12 })
    {
      const Int    qpc    = getScaledChromaQP(qp + qpOff, CHROMA_420);
      const double weight = std::pow(2.0, static_cast<double>(qp - qpc) / 3.0);
      RdCost       refRd;
      BitDepths    bd{};
      bd.recon[0] = 8;
      bd.recon[1] = 8;
      refRd.setLambda(1.0, bd);
      refRd.setDistortionWeight(COMPONENT_Cb, weight);
      refRd.setDistortionWeight(COMPONENT_Cr, weight);

      for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
      {
        const Distortion refDist = refRd.calcDistPart(8, curBuf, origBuf, comp);
        const Distortion fixDist = FixedPointRdCost::calcWeightedSse(8, curBuf, origBuf, comp, qp, qpOff, CHROMA_420);
        const long long  diff    = static_cast<long long>(fixDist) - static_cast<long long>(refDist);
        const long long  tol     = static_cast<long long>((rawSse + 8191ull) >> 13) + 1;
        TEST_CHECK(std::llabs(diff) <= tol);
      }
    }
  }

  // 3. Bit-exact equivalence of division-free 7-step SAO offset derivation vs division-based oracle
  auto refRoundDiv = [](Int64 num, Int64 den) -> Int
  {
    if (num >= 0)
    {
      return static_cast<Int>((num * 2 + den) / (den * 2));
    }
    return -static_cast<Int>(((-num) * 2 + den) / (den * 2));
  };
  auto refDeriveSingleClass = [&](Int typeIdc, int64_t lambdaQ16, uint16_t countU16, int32_t diffS32, Int classOrBand, int64_t& outCost) -> Int
  {
    constexpr Int offsetTh = 7;
    outCost                = lambdaQ16;
    if (countU16 == 0u)
    {
      return 0;
    }
    Int q = Clip3(-offsetTh, offsetTh, refRoundDiv(diffS32, countU16));
    if (typeIdc != SAO_TYPE_BO)
    {
      if ((classOrBand == SAO_CLASS_EO_FULL_VALLEY || classOrBand == SAO_CLASS_EO_HALF_VALLEY) && q < 0)
      {
        q = 0;
      }
      if ((classOrBand == SAO_CLASS_EO_HALF_PEAK || classOrBand == SAO_CLASS_EO_FULL_PEAK) && q > 0)
      {
        q = 0;
      }
    }
    Int     iter    = q;
    Int     outOff  = 0;
    int64_t minCost = lambdaQ16;
    while (iter != 0)
    {
      Int64 rate = (typeIdc == SAO_TYPE_BO) ? (std::abs(iter) + 2) : (std::abs(iter) + 1);
      if (std::abs(iter) == offsetTh)
      {
        --rate;
      }
      const Int64   tempDist = Int64(countU16) * iter * iter - Int64(diffS32) * iter * 2;
      const int64_t tempCost = tempDist * 65536 + lambdaQ16 * static_cast<int64_t>(rate);
      if (tempCost < minCost)
      {
        minCost = tempCost;
        outOff  = iter;
        outCost = tempCost;
      }
      iter = (iter > 0) ? (iter - 1) : (iter + 1);
    }
    return outOff;
  };

  BitDepths depths{};
  depths.recon[0] = 8;
  depths.recon[1] = 8;
  const Bool sliceEnabled[MAX_NUM_COMPONENT] = { 1, 1, 1 };

  uint32_t rng = 0x45A0BEEFu;
  auto nextU32 = [&]() -> uint32_t
  {
    return nextXorShift32(rng);
  };

  for (Int qp : { 0, 12, 22, 27, 32, 37, 51 })
  {
    StaticRateTable rt;
    rt.initForIntraQp(qp);
    const Int qpcCb = getScaledChromaQP(qp - 3, CHROMA_420);
    const Int qpcCr = getScaledChromaQP(qp + 4, CHROMA_420);
    const int64_t lamY = static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(qp));
    const std::array<int64_t, 2> lamC = {
      static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(qpcCb)),
      static_cast<int64_t>(FixedPointRdCost::lambdaDspQ16(qpcCr)),
    };
    const std::array<uint32_t, 2> wC = {
      FixedPointRdCost::chromaWeightForQpcQ12(qp, qpcCb),
      FixedPointRdCost::chromaWeightForQpcQ12(qp, qpcCr),
    };

    for (int trial = 0; trial < 24; ++trial)
    {
      EncSampleAdaptiveOffset::StreamingCtuSaoStats stats{};
      for (Int c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        for (UInt t = 0; t < EncSampleAdaptiveOffset::kNumSaoEoTypes; ++t)
        {
          for (UInt s = 0; s < EncSampleAdaptiveOffset::kNumActiveEoClasses; ++s)
          {
            const uint16_t cnt = (trial == 0) ? 4096u : static_cast<uint16_t>(nextU32() % 4097u);
            int32_t        dif = 0;
            if (cnt > 0u)
            {
              if (trial < 8)
              {
                // Exact rounding-threshold boundary cases: 2*|diff| == (2*k - 1)*cnt (+0, -1, +1)
                const int32_t k     = static_cast<int32_t>((trial % 7) + 1);
                const int32_t edge2 = (2 * k - 1) * static_cast<int32_t>(cnt) + (static_cast<int32_t>(s) - 1);
                dif                 = (edge2 / 2) * ((s < 2u) ? 1 : -1);
              }
              else
              {
                const int32_t maxD = static_cast<int32_t>(cnt) * 255;
                dif                = static_cast<int32_t>(nextU32() % static_cast<uint32_t>(2 * maxD + 1)) - maxD;
              }
            }
            stats[c].eoCount[t][s] = cnt;
            stats[c].eoDiff[t][s]  = dif;
          }
        }
        for (Int b = 0; b < NUM_SAO_BO_CLASSES; ++b)
        {
          const uint16_t cnt = (trial == 1) ? 4096u : static_cast<uint16_t>(nextU32() % 513u);
          int32_t        dif = 0;
          if (cnt > 0u)
          {
            const int32_t maxD = static_cast<int32_t>(cnt) * 31;
            dif                = static_cast<int32_t>(nextU32() % static_cast<uint32_t>(2 * maxD + 1)) - maxD;
          }
          stats[c].boCount[b] = cnt;
          stats[c].boDiff[b]  = dif;
        }
      }

      SAOBlkParam codedGot, reconGot;
      EncSampleAdaptiveOffset::decideSingleCtuFixedPoint(
        CHROMA_420, depths, sliceEnabled, stats, rt, lamY, lamC, wC, nullptr, nullptr, codedGot, reconGot);

      // Verify any chosen NEW mode offsets match the division-based reference oracle identically
      for (Int c = 0; c < MAX_NUM_COMPONENT; ++c)
      {
        const SAOOffset& got = codedGot[c];
        if (got.modeIdc != SAO_MODE_NEW)
        {
          continue;
        }
        const int64_t lamComp = (c == COMPONENT_Y) ? lamY : lamC[c - COMPONENT_Cb];
        if (got.typeIdc == SAO_TYPE_BO)
        {
          int64_t costBO[NUM_SAO_BO_CLASSES]{};
          Int     refOff[NUM_SAO_BO_CLASSES]{};
          for (Int b = 0; b < NUM_SAO_BO_CLASSES; ++b)
          {
            refOff[b] = refDeriveSingleClass(SAO_TYPE_BO, lamComp, stats[c].boCount[b], stats[c].boDiff[b], b, costBO[b]);
          }
          for (Int i = 0; i < 4; ++i)
          {
            const Int band = (got.typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
            TEST_CHECK(got.offset[band] == refOff[band]);
          }
        }
        else
        {
          constexpr Int slotToClass[4] = {
            SAO_CLASS_EO_FULL_VALLEY, SAO_CLASS_EO_HALF_VALLEY, SAO_CLASS_EO_HALF_PEAK, SAO_CLASS_EO_FULL_PEAK
          };
          int64_t dummy = 0;
          for (UInt s = 0; s < 4u; ++s)
          {
            const Int cls = slotToClass[s];
            const Int exp = refDeriveSingleClass(got.typeIdc, lamComp, stats[c].eoCount[got.typeIdc][s],
                                                 stats[c].eoDiff[got.typeIdc][s], cls, dummy);
            TEST_CHECK(got.offset[cls] == exp);
          }
          TEST_CHECK(got.offset[SAO_CLASS_EO_PLAIN] == 0);
        }
      }
    }
  }
}

void testParallelRdoqModesAndTsGating()
{
  // Direct unit check on quantIntRdoq and quantIntParallelRdoq on a 16x16 TU with SDH
  {
    StaticRateTable rt;
    rt.initForIntraQp(22);
    QpParam cQP(22, CHANNEL_TYPE_LUMA, 0, 0, CHROMA_420);
    TuQuantParams qp;
    qp.compID                = COMPONENT_Y;
    qp.log2TrSize            = 4;
    qp.channelBitDepth       = 8;
    qp.maxLog2TrDynamicRange = 15;
    qp.isIntraSlice          = true;
    qp.isIntraCu             = true;
    qp.useTransformSkip      = false;
    qp.useDst                = false;
    qp.extendedPrecision     = false;
    qp.signDataHiding        = true;
    qp.qtCbfCtx              = 0;
    getTUEntropyCodingParameters(qp.codingParameters, 16, 16, COMPONENT_Y, SCAN_DIAG, false);

    std::array<TCoeff, 256> src{};
    uint32_t rng = 0x46B0CAFEu;
    for (size_t i = 0; i < 256; ++i)
    {
      (void)nextXorShift32(rng);
      const Int mag = static_cast<Int>(rng % 16000u) / static_cast<Int>((i >> 3) + 1u);
      src[i]        = static_cast<TCoeff>(((rng & 1u) != 0u) ? -mag : mag);
    }
    const CCoeffBuf srcBuf(src.data(), 16, 16, 16);

    std::array<TCoeff, 256> dstRdoq{}, dstPar{}, dstRdoq2{};
    TCoeff sumRdoq = 0, sumPar = 0, sumRdoq2 = 0;
    quantIntRdoq(qp, rt, srcBuf, CoeffBuf(dstRdoq.data(), 16, 16, 16), sumRdoq, cQP);
    quantIntRdoq(qp, rt, srcBuf, CoeffBuf(dstRdoq2.data(), 16, 16, 16), sumRdoq2, cQP);
    quantIntParallelRdoq(qp, rt, srcBuf, CoeffBuf(dstPar.data(), 16, 16, 16), sumPar, cQP);

    TEST_CHECK(dstRdoq == dstRdoq2 && sumRdoq == sumRdoq2);
    TEST_CHECK(sumPar > 0);
    TCoeff checkSumPar = 0;
    for (size_t i = 0; i < 256; ++i)
    {
      checkSumPar += static_cast<TCoeff>(std::abs(dstPar[i]));
    }
    TEST_CHECK(checkSumPar == sumPar);
  }

  // Verify gradient-gated allowTs4x4 flags (flat -> 0, sharp jump >= 64 -> 1)
  {
    std::array<Pel, 64u * 64u> luma{};
    luma.fill(100);
    // Inject a sharp step edge >= 64 inside 4x4 block (bx=3, by=2) => (lx=12..15, ly=8..11)
    luma[9u * 64u + 14u] = 100 + IntraPreAnalysis::kTsMaxJumpThresh;
    IntraPreAnalysis pre;
    pre.prepareEdges(luma.data(), 64, 64u, 64u);
    const auto& tbl = pre.preAnalysisTable();
    TEST_CHECK(tbl.allowTs4x4[IntraPreAnalysis::CtuPreAnalysisTable::ts4x4SlotIndex(0u, 0u)] == 0u);
    TEST_CHECK(tbl.allowTs4x4[IntraPreAnalysis::CtuPreAnalysisTable::ts4x4SlotIndex(12u, 8u)] == 1u);
    TEST_CHECK(tbl.allowTs4x4[IntraPreAnalysis::CtuPreAnalysisTable::ts4x4SlotIndex(16u, 8u)] == 0u);
  }

  // End-to-end encode checks for FullRdoq and DirectParallelRdoq across 1x1 (192x128), 2x1-lf0 (528x128), QP=0/22/32/37
  for (bool useTwoTiles : { false, true })
  {
    const uint32_t     kW = useTwoTiles ? 528u : 192u;
    constexpr uint32_t kH = 128u;
    std::vector<Pel>   y(kW * kH), cb((kW / 2u) * (kH / 2u)), cr((kW / 2u) * (kH / 2u));
    uint32_t           rng      = 0x12345678u;
    auto               nextByte = [&]() -> Pel
    {
      return nextXorShiftByte(rng);
    };
    for (uint32_t row = 0; row < kH; ++row)
    {
      for (uint32_t col = 0; col < kW; ++col)
      {
        const Pel grad    = static_cast<Pel>((col * 3u + row * 5u) & 0xFFu);
        y[row * kW + col] = (row < kH / 2u) ? static_cast<Pel>((grad + nextByte()) >> 1) : grad;
      }
    }
    for (size_t i = 0; i < cb.size(); ++i)
    {
      cb[i] = static_cast<Pel>(96 + static_cast<Int>(i % 64u));
      cr[i] = static_cast<Pel>(160 - static_cast<Int>(i % 64u));
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(y.data(), static_cast<ptrdiff_t>(kW), kW, kH),
      CPelBuf(cb.data(), static_cast<ptrdiff_t>(kW / 2u), kW / 2u, kH / 2u),
      CPelBuf(cr.data(), static_cast<ptrdiff_t>(kW / 2u), kW / 2u, kH / 2u),
    };

    for (Int qp : { 0, 22, 32, 37 })
    {
      for (FastQuantMode mode : { FastQuantMode::FullRdoq, FastQuantMode::DirectParallelRdoq })
      {
        EncCfg cfg;
        cfg.sourceWidth          = static_cast<Int>(kW);
        cfg.sourceHeight         = static_cast<Int>(kH);
        cfg.frameRate            = 30;
        cfg.framesToBeEncoded    = 1;
        cfg.qp                   = qp;
        cfg.mode                 = EncMode::Fast;
        cfg.fastRmdMode          = FastRmdMode::Gradient10;
        cfg.fastQuantMode        = mode;
        cfg.useTransformSkip     = true;
        cfg.useTransformSkipFast = true;
        cfg.useSignDataHiding    = true;
        cfg.useSAO               = true;
        if (useTwoTiles)
        {
          cfg.tileUniformSpacing      = true;
          cfg.numTileColumnsMinus1    = 1;
          cfg.lfCrossTileBoundaryFlag = false;
        }

        EncLib      enc;
        std::string err;
        TEST_CHECK(enc.init(cfg, &err));
        std::vector<NalUnitPacket> au1, au2;
        Picture                    rec1, rec2;
        EncFrameStats              st1, st2;
        enc.encodePicture(0, org, au1, rec1, &st1);
        enc.encodePicture(0, org, au2, rec2, &st2);
        TEST_CHECK(!au1.empty() && st1.bits > 0u);
        TEST_CHECK(au1.size() == au2.size() && st1.bits == st2.bits);
        for (size_t k = 0; k < au1.size(); ++k)
        {
          TEST_CHECK(au1[k].nalUnitData == au2[k].nalUnitData);
        }
        enc.destroy();
      }
    }
  }
}

void testWorstCaseBinByteSafetyValve()
{
  // 1. Exact bin-count equivalence: StaticRateEstimator::countCoeffLevelsBins == CABACWriter::codeCoeffLevels.
  {
    SequenceParams sps;
    PictureParams  pps;
    Slice          slice;
    slice.sps = sps;
    slice.pps = pps;
    slice.sliceType = I_SLICE;

    OutputBitstream bs;
    BinEncoder      binEnc;
    CABACWriter     writer(binEnc);

    for (UInt log2Size : { 2u, 3u, 4u, 5u })
    {
      const UInt width       = 1u << log2Size;
      const UInt totalCoeffs = width * width;
      std::vector<TCoeff> coeff(totalCoeffs, 0);
      uint32_t            rng = 0x13579BDFu ^ log2Size;
      auto nextU32 = [&rng]() -> uint32_t
      {
        return nextXorShift32(rng);
      };
      for (UInt i = 0u; i < totalCoeffs; ++i)
      {
        const uint32_t r = nextU32() & 15u;
        if (r < 11u)
        {
          const Int mag = (r == 0u) ? static_cast<Int>((nextU32() % 600u) + 1u)
                                    : static_cast<Int>((nextU32() % 12u) + 1u);
          coeff[i] = ((nextU32() & 1u) != 0u) ? -mag : mag;
        }
      }
      // Guarantee non-empty.
      if (coeff[0] == 0)
      {
        coeff[0] = 5;
      }

      for (bool sdh : { false, true })
      {
        for (ComponentID comp : { COMPONENT_Y, COMPONENT_Cb })
        {
          if (comp == COMPONENT_Cb && width == 32u)
          {
            continue;
          }
          slice.pps.signDataHidingEnabled = sdh;
          TUEntropyCodingParameters params;
          getTUEntropyCodingParameters(params, width, width, comp, SCAN_DIAG, false);

          CodingUnit cu;
          cu.lumaArea               = Area(0, 0, width, width);
          cu.numPUs                 = 1u;
          cu.pus[0].lumaArea        = cu.lumaArea;
          cu.pus[0].lumaIntraMode   = static_cast<uint8_t>(PLANAR_IDX);
          cu.chromaIntraMode        = static_cast<uint8_t>(DM_CHROMA_IDX);

          bs.clear();
          binEnc.init(&bs);
          writer.initCtxModels(slice);
          writer.start();
          binEnc.setBinCountingEnableFlag(true);
          binEnc.setBinsCoded(0u);
          const CCoeffBuf cBuf(coeff.data(), static_cast<ptrdiff_t>(width), width, width);
          (void)writer.estimateIntraChromaBlockBits(cu, comp, true, false, cBuf, slice, 0u);
          const uint32_t actualBins = binEnc.getBinsCoded();
          binEnc.finish();
          binEnc.uninit();

          const bool     tsEligible = slice.pps.useTransformSkip &&
                                      (width <= (1u << slice.pps.log2MaxTransformSkipBlockSize));
          const uint32_t estBins = (tsEligible ? 1u : 0u) +
                                   StaticRateEstimator::countCoeffLevelsBins(
                                     coeff.data(), width, width, comp, slice, params, sdh);
          TEST_CHECK(estBins == actualBins);
        }
      }
    }
  }

  // 2. Unit test repairSdhParityMonotonic: Case 1 (|c| >= 2) and Case 2 (all |c| == 1 in (firstNZ, lastNZ]).
  {
    TUEntropyCodingParameters params;
    getTUEntropyCodingParameters(params, 4u, 4u, COMPONENT_Y, SCAN_DIAG, false);

    // Case 1: firstNZ = 0 (+1, signBit=0), lastNZ = 4 (+2), absSum = 3 (odd != 0).
    // Expected: coeff[scan[4]] decremented from +2 to +1; firstNZ & lastNZ untouched; absSum = 2 (even).
    {
      TCoeff blk[16]{};
      blk[params.scan[0]] = 1;
      blk[params.scan[4]] = 2;
      const TCoeff sum = repairSdhParityMonotonic(blk, 4u, 4u, params);
      TEST_CHECK(blk[params.scan[0]] == 1);
      TEST_CHECK(blk[params.scan[4]] == 1);
      TEST_CHECK(sum == 2);
    }

    // Case 1 negative: firstNZ = 0 (-1, signBit=1), lastNZ = 5 (-3), absSum = 4 (even != 1).
    // Expected: coeff[scan[5]] decremented in magnitude from -3 to -2; absSum = 3 (odd).
    {
      TCoeff blk[16]{};
      blk[params.scan[0]] = -1;
      blk[params.scan[5]] = -3;
      const TCoeff sum = repairSdhParityMonotonic(blk, 4u, 4u, params);
      TEST_CHECK(blk[params.scan[0]] == -1);
      TEST_CHECK(blk[params.scan[5]] == -2);
      TEST_CHECK(sum == 3);
    }

    // Case 2: firstNZ = 0 (+1, signBit=0), pos 2 (+1), lastNZ = 4 (-1), absSum = 3 (odd != 0).
    // All non-zero in (firstNZ, lastNZ] have |c| == 1 -> lastNZ (scan[4]) is zeroed; absSum = 2.
    {
      TCoeff blk[16]{};
      blk[params.scan[0]] = 1;
      blk[params.scan[2]] = 1;
      blk[params.scan[4]] = -1;
      const TCoeff sum = repairSdhParityMonotonic(blk, 4u, 4u, params);
      TEST_CHECK(blk[params.scan[0]] == 1);
      TEST_CHECK(blk[params.scan[2]] == 1);
      TEST_CHECK(blk[params.scan[4]] == 0);
      TEST_CHECK(sum == 2);
    }
  }

  // 3. End-to-end EncMode::Fast stress tests (white noise across QP, boundary CTUs, low-latency 2x1-lf0-s3).
  auto makeNoise = [](int w, int h, uint32_t seed,
                      std::vector<Pel>& y, std::vector<Pel>& u, std::vector<Pel>& v)
  {
    y.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    u.resize(static_cast<size_t>(w / 2) * static_cast<size_t>(h / 2));
    v.resize(static_cast<size_t>(w / 2) * static_cast<size_t>(h / 2));
    uint32_t state = seed;
    auto nextByte = [&state]() -> Pel
    {
      return nextXorShiftByte(state);
    };
    for (Pel& p : y) { p = nextByte(); }
    for (Pel& p : u) { p = nextByte(); }
    for (Pel& p : v) { p = nextByte(); }
  };

  struct StressCase
  {
    int  w;
    int  h;
    int  qp;
    bool useSao;
    bool twoTileS3;
  };
  const StressCase cases[] = {
    { 64, 64, 0, true, false },
    { 64, 64, 0, false, false },
    { 64, 64, 2, true, false },
    { 64, 64, 4, true, false },
    { 64, 64, 8, true, false },
    { 64, 64, 12, true, false },
    { 64, 64, 22, true, false },
    { 64, 64, 51, true, false },
    { 192, 120, 0, true, false },
    { 192, 120, 4, true, false },
    { 512, 120, 0, true, true },
  };

  for (const StressCase& sc : cases)
  {
    std::vector<Pel> y, u, v;
    makeNoise(sc.w, sc.h, 0xCAFEBABEu ^ static_cast<uint32_t>(sc.w * 31 + sc.qp), y, u, v);
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(y.data(), sc.w, static_cast<UInt>(sc.w), static_cast<UInt>(sc.h)),
      CPelBuf(u.data(), sc.w / 2, static_cast<UInt>(sc.w / 2), static_cast<UInt>(sc.h / 2)),
      CPelBuf(v.data(), sc.w / 2, static_cast<UInt>(sc.w / 2), static_cast<UInt>(sc.h / 2)),
    };

    EncCfg cfg;
    cfg.mode                  = EncMode::Fast;
    cfg.sourceWidth           = sc.w;
    cfg.sourceHeight          = sc.h;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = sc.qp;
    cfg.maxPartitionDepth     = 4;
    cfg.quadtreeTULog2MinSize = 2;
    cfg.quadtreeTULog2MaxSize = 5;
    cfg.useTransformSkip      = true;
    cfg.useTransformSkipFast  = true;
    cfg.useSignDataHiding     = true;
    cfg.useSAO                = sc.useSao;
    if (sc.twoTileS3)
    {
      cfg.tileUniformSpacing      = true;
      cfg.numTileColumnsMinus1    = 1;
      cfg.lfCrossTileBoundaryFlag = false;
      cfg.sliceMode               = 3;
      cfg.sliceArgument           = 1;
    }

    EncLib      enc;
    std::string err;
    TEST_CHECK(enc.init(cfg, &err));

#ifdef EDABK_ENABLE_BENCH_COUNTERS
    BenchCounters::instance().reset();
#endif
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              st;
    enc.encodePicture(0, org, au, rec, &st);
    TEST_CHECK(!au.empty() && st.bits > 0u);
#ifdef EDABK_ENABLE_BENCH_COUNTERS
    const BenchCounters bc = BenchCounters::instance();
    TEST_CHECK(bc.cabacEstCalls == 0u && bc.cabacEstBitCalls == 0u);
    TEST_CHECK(bc.maxCabacBinsPerCtu <= FlatEncCu::kMaxBinsPerCtu);
    TEST_CHECK(bc.maxCabacBytesPerCtu <= CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit);
#endif
    enc.destroy();
  }

  // 4. Independent BinEncoder bin-cap check (runs even when EDABK_ENABLE_BENCH_COUNTERS is OFF)
  //    and forced Tier 3 minimal-zero fallback verification on full (64x64) and partial (40x40) CTUs.
  for (bool forceTier3 : { false, true })
  {
    const std::vector<std::pair<Int, Int>> dims = forceTier3
      ? std::vector<std::pair<Int, Int>>{ { 64, 64 }, { 40, 40 } }
      : std::vector<std::pair<Int, Int>>{ { 64, 64 } };
    for (const auto& [w, h] : dims)
    {
      std::vector<Pel> y, u, v;
      makeNoise(w, h, 0xA5A55A5Au ^ static_cast<uint32_t>(w * 17 + (forceTier3 ? 9 : 1)), y, u, v);
      const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
        CPelBuf(y.data(), w, static_cast<UInt>(w), static_cast<UInt>(h)),
        CPelBuf(u.data(), w / 2, static_cast<UInt>(w / 2), static_cast<UInt>(h / 2)),
        CPelBuf(v.data(), w / 2, static_cast<UInt>(w / 2), static_cast<UInt>(h / 2)),
      };

      SequenceParams sps;
      sps.picWidth     = w;
      sps.picHeight    = h;
      sps.ctuWidth                             = 64u;
      sps.ctuHeight                            = 64u;
      sps.chromaFormat                         = CHROMA_420;
      sps.bitDepths.recon[CHANNEL_TYPE_LUMA]   = 8;
      sps.bitDepths.recon[CHANNEL_TYPE_CHROMA] = 8;
      PictureParams pps;
      pps.useTransformSkip      = true;
      pps.signDataHidingEnabled = true;
      Picture pic;
      pic.create(sps, pps);
      Slice& slice            = pic.slices[0];
      slice.sliceType         = I_SLICE;
      slice.sliceQp           = 0;
      slice.saoEnabledFlag[0] = false;
      slice.saoEnabledFlag[1] = false;

      TrQuant trQuant;
      trQuant.init(32u, false, false, false, true);
      trQuant.setFlatScalingList(sps.maxLog2TrDynamicRange, sps.bitDepths);
      StaticRateTable rateTable;
      rateTable.initForIntraQp(0);
      FlatEncCu flatCu(trQuant, rateTable, true, FastRmdMode::Gradient10, FastQuantMode::DirectParallelRdoq);
      if (forceTier3)
      {
        flatCu.setMaxIntraBinsPerCtuForTesting(64u);
      }

      IntraStreamRefs refs{};
      flatCu.compressCtuStreaming(pic, 0u, slice, org, refs);

      if (forceTier3)
      {
        bool sawLeaf = false;
        pic.pcs.traverseCtuLeaves(0u, [&](const CodingUnit& cu, bool)
        {
          sawLeaf = true;
          TEST_CHECK(cu.chromaIntraMode == static_cast<uint8_t>(DM_CHROMA_IDX));
          TEST_CHECK(cu.resolvedChromaDir() == static_cast<UInt>(DC_IDX));
          for (UInt p = 0u; p < cu.numPUs; ++p)
          {
            TEST_CHECK(cu.pus[p].lumaIntraMode == static_cast<uint8_t>(DC_IDX));
          }
          for (const RQTNode& node : cu.rqt.nodes)
          {
            for (UInt c = 0u; c < MAX_NUM_COMPONENT; ++c)
            {
              TEST_CHECK(!node.tb[c].cbf);
            }
          }
        });
        TEST_CHECK(sawLeaf);
      }

      OutputBitstream bs;
      BinEncoder      binEnc;
      EncSlice        encSlice;
      binEnc.setBinCountingEnableFlag(true);
      encSlice.beginSliceEncode(pic, 0u, binEnc);
      binEnc.setBinsCoded(0u);
      encSlice.encodeSingleCtu(pic, slice, 0u, nullptr, binEnc, &bs);
      const uint32_t codedBins = binEnc.getBinsCoded();
      UInt           dummyBins = 0u;
      encSlice.finishSliceEncode(slice, binEnc, dummyBins);

      if (forceTier3)
      {
        TEST_CHECK(codedBins > 0u && codedBins < 256u);
      }
      else
      {
        TEST_CHECK(codedBins <= FlatEncCu::kMaxBinsPerCtu);
      }
      TEST_CHECK(bs.getByteStreamLength() > 0u &&
                 bs.getByteStreamLength() <= CtuStreamPipeline::kMaxCabacBytesPerCtu8Bit + 256u);
    }
  }
}

void testHardeningBoundsChroma400AndChromaTsCausality()
{
  // 1. Transform entry-point geometry validation rejects unsupported sizes before copying.
  for (UInt badDim : { 0u, 6u, 64u })
  {
    const UInt safeDim = (badDim == 0u) ? 4u : badDim;
    std::vector<Pel>    res(safeDim * safeDim, 0);
    std::vector<TCoeff> coeff(safeDim * safeDim, 0);
    bool                fwdThrew = false;
    bool                invThrew = false;
    try
    {
      forwardTransform2D(8, false,
                         CPelBuf(res.data(), static_cast<ptrdiff_t>(badDim), badDim, badDim),
                         CoeffBuf(coeff.data(), static_cast<ptrdiff_t>(badDim), badDim, badDim),
                         15);
    }
    catch (const std::invalid_argument&)
    {
      fwdThrew = true;
    }
    try
    {
      inverseTransform2D(8, false,
                         CCoeffBuf(coeff.data(), static_cast<ptrdiff_t>(badDim), badDim, badDim),
                         PelBuf(res.data(), static_cast<ptrdiff_t>(badDim), badDim, badDim),
                         15);
    }
    catch (const std::invalid_argument&)
    {
      invThrew = true;
    }
    TEST_CHECK(fwdThrew && invThrew);
  }

  // 2. Deblocking filter skips chroma cleanly on CHROMA_400 pictures (Cb/Cr planes null).
  {
    SequenceParams sps;
    sps.picWidth     = 64;
    sps.picHeight    = 64;
    sps.ctuWidth     = 64;
    sps.ctuHeight    = 64;
    sps.chromaFormat = CHROMA_400;
    PictureParams pps;
    Picture       pic;
    pic.create(sps, pps);
    TEST_CHECK(pic.recPlanes[COMPONENT_Cb].view().buf == nullptr);
    TEST_CHECK(pic.recPlanes[COMPONENT_Cr].view().buf == nullptr);

    CodingUnit cu;
    cu.cuId                = pic.pcs.computeCuId(0u, Position(0, 0));
    cu.ctuRsAddr           = 0u;
    cu.sliceStartCtuTsAddr = 0u;
    cu.tileIdx             = 0u;
    cu.lumaArea            = Area(0, 0, 64, 64);
    cu.cuDepth             = 0u;
    cu.partSize            = SIZE_2Nx2N;
    cu.qp                  = 32;
    cu.numPUs              = 1u;
    cu.pus[0].lumaArea     = Area(0, 0, 64, 64);
    RQTNode root;
    root.lumaArea = Area(0, 0, 64, 64);
    root.isSplit  = false;
    cu.rqt.nodes.push_back(root);
    pic.pcs.publishCuLeaf(cu);
    deblockIntraPicture(pic);
  }

  // 3. Level=none still enforces maximum supported picture dimensions.
  {
    EncCfg cfg;
    cfg.level             = "none";
    cfg.framesToBeEncoded = 1;
    cfg.frameRate         = 30;
    cfg.sourceWidth       = 32768;
    cfg.sourceHeight      = 64;
    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(!enc.init(cfg, &errMsg) && !errMsg.empty());

    cfg.sourceWidth  = 8192;
    cfg.sourceHeight = 8192;
    errMsg.clear();
    TEST_CHECK(!enc.init(cfg, &errMsg) && !errMsg.empty());
  }

  // 4. Multi-TB chroma TransformSkip (tuMax=3, TransformSkip=1, TransformSkipFast=0) encodes cleanly.
  {
    const Int        w = 64, h = 64;
    std::vector<Pel> y(static_cast<size_t>(w * h));
    std::vector<Pel> u(static_cast<size_t>((w / 2) * (h / 2)));
    std::vector<Pel> v(static_cast<size_t>((w / 2) * (h / 2)));
    uint32_t         rng = 0x13572468u;
    auto nextByte = [&]() -> Pel {
      return nextXorShiftByte(rng);
    };
    for (Pel& p : y) p = nextByte();
    for (Int py = 0; py < h / 2; ++py)
    {
      for (Int px = 0; px < w / 2; ++px)
      {
        const bool edge = ((px & 3) == 0) || ((py & 3) == 0);
        u[static_cast<size_t>(py * (w / 2) + px)] = edge ? 240 : 16;
        v[static_cast<size_t>(py * (w / 2) + px)] = ((px ^ py) & 1) ? 235 : 20;
      }
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(y.data(), w, w, h),
      CPelBuf(u.data(), w / 2, w / 2, h / 2),
      CPelBuf(v.data(), w / 2, w / 2, h / 2),
    };
    EncCfg cfg;
    cfg.mode                  = EncMode::Fast;
    cfg.sourceWidth           = w;
    cfg.sourceHeight          = h;
    cfg.frameRate             = 30;
    cfg.framesToBeEncoded     = 1;
    cfg.qp                    = 12;
    cfg.quadtreeTULog2MaxSize = 3u;
    cfg.quadtreeTULog2MinSize = 2u;
    cfg.useTransformSkip      = true;
    cfg.useTransformSkipFast  = false;
    EncLib enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              st;
    enc.encodePicture(0, org, au, rec, &st);
    TEST_CHECK(!au.empty() && st.bits > 0u);
    enc.destroy();
  }
}

void testChromaSadEquivalenceAndTies()
{
  auto getAllowed = [](UInt lumaMode, UInt outList[NUM_CHROMA_MODE])
  {
    outList[0] = PLANAR_IDX;
    outList[1] = VER_IDX;
    outList[2] = HOR_IDX;
    outList[3] = DC_IDX;
    outList[4] = DM_CHROMA_IDX;
    for (Int i = 0; i < NUM_CHROMA_MODE - 1; ++i)
    {
      if (lumaMode == outList[i])
      {
        outList[i] = 34u;
        break;
      }
    }
  };

  auto checkPattern = [&](UInt lumaMode, Int keepTotal, const uint32_t sad5[NUM_CHROMA_MODE])
  {
    UInt allowed[NUM_CHROMA_MODE]{};
    getAllowed(lumaMode, allowed);
    uint32_t sad4[4]{};
    for (Int i = 0; i < 4; ++i)
    {
      const UInt target = allowed[i];
      for (Int j = 0; j < NUM_CHROMA_MODE; ++j)
      {
        if (IntraRdoSearch::kChromaParallelFixed5[static_cast<size_t>(j)] == target)
        {
          sad4[i] = sad5[j];
          break;
        }
      }
    }
    UInt      out4[NUM_CHROMA_MODE]{};
    UInt      out5[NUM_CHROMA_MODE]{};
    const Int n4 = IntraRdoSearch::selectChromaModesFromSad4(allowed, sad4, keepTotal, out4);
    const Int n5 = IntraRdoSearch::selectChromaModesFromSad5(lumaMode, sad5, keepTotal, out5);
    TEST_CHECK(n4 == keepTotal && n5 == keepTotal);
    TEST_CHECK(out4[keepTotal - 1] == DM_CHROMA_IDX);
    for (Int k = 0; k < keepTotal; ++k)
    {
      TEST_CHECK(out4[k] == out5[k]);
    }
    // Verify canonical order matches allowed[0..3] index order.
    Int prevIdx = -1;
    for (Int k = 0; k < keepTotal - 1; ++k)
    {
      Int curIdx = -1;
      for (Int m = 0; m < 4; ++m)
      {
        if (allowed[m] == out4[k])
        {
          curIdx = m;
          break;
        }
      }
      TEST_CHECK(curIdx > prevIdx);
      prevIdx = curIdx;
    }
  };

  uint32_t rngState = 0x2320CAFEu;
  auto nextRng = [&rngState]() -> uint32_t
  {
    rngState ^= rngState << 13u;
    rngState ^= rngState >> 17u;
    rngState ^= rngState << 5u;
    return rngState & 0x3Fu;
  };

  const uint32_t patterns[12][NUM_CHROMA_MODE] = {
    { 10, 10, 10, 10, 10 }, // all equal
    { 10, 10, 20, 30, 40 }, // prefix tie
    { 40, 30, 10, 10, 50 }, // suffix tie
    { 50, 10, 10, 20, 10 }, // middle + mode34 tie
    {  1,  2,  3,  4,  5 }, // strictly ascending
    {  5,  4,  3,  2,  1 }, // strictly descending
    { 20,  5, 20,  5,  5 }, // alternating tie
    { 10, 20, 30, 40,  5 }, // mode34 uniquely lowest
    { 10, 20, 10, 20, 10 }, // 3-way tie including mode34
    { 15,  5,  5,  5, 15 }, // 3-way tie excluding mode0/34
    {  0,  0,  0,  0,  0 }, // all zero
    { nextRng(), nextRng(), nextRng(), nextRng(), nextRng() },
  };

  for (UInt lumaMode = 0u; lumaMode < 35u; ++lumaMode)
  {
    for (Int keepTotal : { 2, 3, 4 })
    {
      for (Int p = 0; p < 12; ++p)
      {
        checkPattern(lumaMode, keepTotal, patterns[p]);
      }
      for (Int r = 0; r < 8; ++r)
      {
        const uint32_t randSad[NUM_CHROMA_MODE] = {
          nextRng() & 3u, nextRng() & 3u, nextRng() & 3u, nextRng() & 3u, nextRng() & 3u
        };
        checkPattern(lumaMode, keepTotal, randSad);
      }
    }
  }

  // Trigger live debug equivalence asserts on real 16x16/32x32/64x64 CUs across QP 0, 22, 32, 51.
  auto runFastCheck = [](Int srcW, Int srcH, Int encW, Int encH, Int qp, uint32_t seed)
  {
    std::vector<Pel> y(static_cast<size_t>(srcW) * srcH);
    std::vector<Pel> u(static_cast<size_t>(srcW / 2) * (srcH / 2));
    std::vector<Pel> v(static_cast<size_t>(srcW / 2) * (srcH / 2));
    uint32_t st = seed;
    for (Pel& p : y) p = nextXorShiftByte(st);
    for (Pel& p : u) p = static_cast<Pel>(64u + (nextXorShiftByte(st) & 127u));
    for (Pel& p : v) p = static_cast<Pel>(64u + (nextXorShiftByte(st) & 127u));
    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(y.data(), srcW, static_cast<UInt>(srcW), static_cast<UInt>(srcH)),
      CPelBuf(u.data(), srcW / 2, static_cast<UInt>(srcW / 2), static_cast<UInt>(srcH / 2)),
      CPelBuf(v.data(), srcW / 2, static_cast<UInt>(srcW / 2), static_cast<UInt>(srcH / 2)),
    };
    EncCfg cfg;
    cfg.mode              = EncMode::Fast;
    cfg.sourceWidth       = encW;
    cfg.sourceHeight      = encH;
    cfg.confWinRight      = encW - srcW;
    cfg.confWinBottom     = encH - srcH;
    cfg.framesToBeEncoded = 1;
    cfg.qp                = qp;
    cfg.useSAO            = true;
    EncLib enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));
    std::vector<NalUnitPacket> au;
    Picture                    rec;
    EncFrameStats              stats;
    enc.encodePicture(0, org, au, rec, &stats);
    TEST_CHECK(!au.empty() && stats.bits > 0u);
    enc.destroy();
  };

  for (Int qp : { 0, 22, 32, 51 })
  {
    runFastCheck(64, 64, 64, 64, qp, static_cast<uint32_t>(1100 + qp));
    runFastCheck(128, 128, 128, 128, qp, static_cast<uint32_t>(2200 + qp));
    runFastCheck(130, 98, 136, 104, qp, static_cast<uint32_t>(3300 + qp));
  }
}

} // namespace

void runOptimizationAndSafetyTests()
{
  testFastRmdGradientEdgeCases();
  testPreAnalysisDecouplingAndGradientRmd();
  testSaoDivFreeRamShrinkAndDspRdCost();
  testParallelRdoqModesAndTsGating();
  testWorstCaseBinByteSafetyValve();
  testHardeningBoundsChroma400AndChromaTsCausality();
  testChromaSadEquivalenceAndTies();
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  testBenchCountersExactGeometry();
  testBenchCountersCabacAndTileImbalance();
#endif
}
