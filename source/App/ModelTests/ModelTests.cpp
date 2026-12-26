/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "CommonLib/BenchCounters.h"
#include "CommonLib/BitStream.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/Contexts.h"
#include "CommonLib/DeblockingFilter.h"
#include "CommonLib/ParameterSets.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/Quant.h"
#include "CommonLib/QuantRDOQ.h"
#include "CommonLib/RdCost.h"
#include "CommonLib/Rom.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "CommonLib/Slice.h"
#include "CommonLib/Transform.h"
#include "CommonLib/TrQuant.h"
#include "CommonLib/FixedPointQuant.h"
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
namespace
{
thread_local uint64_t g_testAllocCount  = 0;
thread_local bool     g_testTrackAllocs = false;
} // namespace

#if defined(__GNUC__)
#define EDABK_NOINLINE __attribute__((noinline))
#else
#define EDABK_NOINLINE
#endif

EDABK_NOINLINE void* operator new(std::size_t sz)
{
  if (g_testTrackAllocs)
  {
    ++g_testAllocCount;
  }
  void* p = std::malloc(sz ? sz : 1u);
  if (!p)
  {
    throw std::bad_alloc();
  }
  return p;
}

EDABK_NOINLINE void* operator new[](std::size_t sz)
{
  return ::operator new(sz);
}

EDABK_NOINLINE void operator delete(void* p) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete[](void* p) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete(void* p, std::size_t) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete[](void* p, std::size_t) noexcept
{
  std::free(p);
}
#endif

static_assert(!std::is_copy_constructible_v<Quant>, "Quant must be non-copyable");
static_assert(!std::is_copy_assignable_v<Quant>, "Quant must be non-copy-assignable");
static_assert(!std::is_move_constructible_v<Quant>, "Quant must be non-movable");
static_assert(!std::is_move_assignable_v<Quant>, "Quant must be non-move-assignable");
static_assert(!std::is_copy_constructible_v<QuantRDOQ>, "QuantRDOQ must be non-copyable");
static_assert(!std::is_copy_assignable_v<QuantRDOQ>, "QuantRDOQ must be non-copy-assignable");
static_assert(!std::is_move_constructible_v<QuantRDOQ>, "QuantRDOQ must be non-movable");
static_assert(!std::is_move_assignable_v<QuantRDOQ>, "QuantRDOQ must be non-move-assignable");

#define TEST_CHECK(cond)                                                                                \
  do                                                                                                    \
  {                                                                                                     \
    if (!(cond))                                                                                        \
    {                                                                                                   \
      std::cerr << "TEST_CHECK failed (" << __FILE__ << ":" << __LINE__ << "): " << #cond << std::endl; \
      std::exit(1);                                                                                     \
    }                                                                                                   \
  } while (false)

namespace
{

void testCase1NxN8x8Chroma420()
{
  PictureCodingStructure pcs;
  pcs.initPicture(64, 64, 64, 3, 5, 2);

  CodingUnit cu;
  cu.cuId                = pcs.computeCuId(0, Position(0, 0));
  cu.ctuRsAddr           = 0;
  cu.sliceStartCtuTsAddr = 0;
  cu.tileIdx             = 0;
  cu.lumaArea            = Area(0, 0, 8, 8);
  cu.cuDepth             = 3;
  cu.partSize            = SIZE_NxN;
  cu.qp                  = 32;
  cu.chromaIntraMode     = static_cast<uint8_t>(DM_CHROMA_IDX);
  cu.numPUs              = 4;
  cu.pus[0]              = { Area(0, 0, 4, 4), 26 };
  cu.pus[1]              = { Area(4, 0, 4, 4), 10 };
  cu.pus[2]              = { Area(0, 4, 4, 4), 0 };
  cu.pus[3]              = { Area(4, 4, 4, 4), 1 };

  cu.rqt.nodes.resize(5);
  auto& root         = cu.rqt.nodes[0];
  root.lumaArea      = Area(0, 0, 8, 8);
  root.parentIdx     = -1;
  root.trDepth       = 0;
  root.isSplit       = true;
  root.splitSignaled = false;
  root.childIdx      = { 1, 2, 3, 4 };
  root.tb[COMPONENT_Cb] = { true, true, false, pcs.computeCoeffOffset(0, Position(0, 0), COMPONENT_Cb), Size(4, 4) };
  root.tb[COMPONENT_Cr] = { true, false, false, pcs.computeCoeffOffset(0, Position(0, 0), COMPONENT_Cr), Size(4, 4) };

  const std::array<bool, 4> cbfY = { true, false, false, false };
  for (int q = 0; q < 4; ++q)
  {
    auto& leaf         = cu.rqt.nodes[static_cast<size_t>(q + 1)];
    const int32_t lx   = (q & 1) * 4;
    const int32_t ly   = ((q >> 1) & 1) * 4;
    leaf.lumaArea      = Area(lx, ly, 4, 4);
    leaf.parentIdx     = 0;
    leaf.trDepth       = 1;
    leaf.isSplit       = false;
    leaf.splitSignaled = false;
    leaf.tb[COMPONENT_Y] = { true, cbfY[static_cast<size_t>(q)], false, pcs.computeCoeffOffset(0, Position(lx, ly), COMPONENT_Y), Size(4, 4) };
  }

  pcs.publishCuLeaf(cu);

  TEST_CHECK(cu.rqt.findActiveTB(0, COMPONENT_Y) == nullptr);
  TEST_CHECK(cu.rqt.findActiveTB(0, COMPONENT_Cb) == &cu.rqt.nodes[0].tb[COMPONENT_Cb]);
  TEST_CHECK(cu.rqt.findActiveTB(4, COMPONENT_Y) == &cu.rqt.nodes[4].tb[COMPONENT_Y]);
  TEST_CHECK(cu.rqt.findActiveTB(4, COMPONENT_Cb) == &cu.rqt.nodes[0].tb[COMPONENT_Cb]);

  TEST_CHECK(cu.rqt.effectiveCbf(0, COMPONENT_Y) == true);
  TEST_CHECK(cu.rqt.effectiveCbf(4, COMPONENT_Y) == false);
  TEST_CHECK(cu.rqt.effectiveCbf(0, COMPONENT_Cb) == true);
  TEST_CHECK(cu.rqt.effectiveCbf(4, COMPONENT_Cb) == true);
  TEST_CHECK(cu.rqt.effectiveCbf(4, COMPONENT_Cr) == false);

  TEST_CHECK(cu.puAtLuma(Position(5, 1)).lumaIntraMode == 10);
  TEST_CHECK(cu.resolvedChromaDir() == 26);

  std::array<int32_t, 3> mpm1{};
  deriveIntraLumaMPM(pcs, Position(4, 0), 0, 0, &cu, mpm1);
  TEST_CHECK(mpm1[0] == 26 && mpm1[1] == 1 && mpm1[2] == 0);
}

void testCase3OverwriteAndCrossCtu()
{
  PictureCodingStructure pcs;
  pcs.initPicture(128, 64, 64, 3, 5, 2);

  const auto makeSimpleCu = [&](uint32_t ctuRsAddr, Area area, uint8_t depth, uint8_t lumaMode, Pel recVal, TCoeff coeff0)
  {
    CodingUnit cu;
    cu.cuId                = pcs.computeCuId(ctuRsAddr, area.pos());
    cu.ctuRsAddr           = ctuRsAddr;
    cu.sliceStartCtuTsAddr = 0;
    cu.tileIdx             = 0;
    cu.lumaArea            = area;
    cu.cuDepth             = depth;
    cu.partSize            = SIZE_2Nx2N;
    cu.qp                  = 32;
    cu.numPUs              = 1;
    cu.pus[0]              = { area, lumaMode };

    cu.rqt.nodes.resize(1);
    auto& root              = cu.rqt.nodes[0];
    root.lumaArea           = area;
    root.trDepth            = 0;
    root.isSplit            = false;
    root.tb[COMPONENT_Y]    = { true, true, false, pcs.computeCoeffOffset(ctuRsAddr, area.pos(), COMPONENT_Y), area.size() };
    root.tb[COMPONENT_Cb]   = { true, false, false, pcs.computeCoeffOffset(ctuRsAddr, area.pos(), COMPONENT_Cb), lumaToChroma420(area.size()) };
    root.tb[COMPONENT_Cr]   = { true, false, false, pcs.computeCoeffOffset(ctuRsAddr, area.pos(), COMPONENT_Cr), lumaToChroma420(area.size()) };

    pcs.tbCoeffsMutable(COMPONENT_Y, root.tb[COMPONENT_Y]).at(0, 0) = coeff0;
    pcs.publishCuLeaf(cu);

    std::vector<Pel> bufY(area.area(), recVal);
    const Size       cSize = lumaToChroma420(area.size());
    std::vector<Pel> bufU(cSize.area(), Pel(128));
    std::vector<Pel> bufV(cSize.area(), Pel(128));
    pcs.publishRecRegion(area,
                         CPelBuf(bufY.data(), static_cast<ptrdiff_t>(area.width), area.size()),
                         CPelBuf(bufU.data(), static_cast<ptrdiff_t>(cSize.width), cSize),
                         CPelBuf(bufV.data(), static_cast<ptrdiff_t>(cSize.width), cSize));
  };

  makeSimpleCu(0, Area(0, 0, 8, 8), 3, 26, Pel(101), TCoeff(11));
  makeSimpleCu(0, Area(8, 0, 8, 8), 3, 10, Pel(102), TCoeff(12));
  makeSimpleCu(0, Area(0, 8, 8, 8), 3, 0, Pel(103), TCoeff(13));
  makeSimpleCu(0, Area(8, 8, 8, 8), 3, 1, Pel(104), TCoeff(14));

  const CodingUnit* c0 = pcs.cuAtLuma(Position(7, 0));
  TEST_CHECK(c0 != nullptr && c0->cuDepth == 3 && c0->pus[0].lumaIntraMode == 26);
  TEST_CHECK(pcs.preFilterRec().planeBuf(COMPONENT_Y).at(7, 0) == Pel(101));

  const uint32_t sharedId = pcs.computeCuId(0, Position(0, 0));
  const uint32_t c1Id     = pcs.computeCuId(0, Position(8, 0));
  const uint32_t c2Id     = pcs.computeCuId(0, Position(0, 8));
  const uint32_t c3Id     = pcs.computeCuId(0, Position(8, 8));
  TEST_CHECK(pcs.isSlotActive(c1Id) && pcs.isSlotActive(c2Id) && pcs.isSlotActive(c3Id));

  const Area pArea(0, 0, 16, 16);
  pcs.clearRegion(0, pArea);
  makeSimpleCu(0, pArea, 2, 18, Pel(77), TCoeff(99));

  TEST_CHECK(!pcs.isSlotActive(c1Id) && !pcs.isSlotActive(c2Id) && !pcs.isSlotActive(c3Id));
  for (int32_t y = 0; y < 16; y += 4)
  {
    for (int32_t x = 0; x < 16; x += 4)
    {
      const CodingUnit* cell = pcs.cuAtLuma(Position(x, y));
      TEST_CHECK(cell != nullptr && cell->cuId == sharedId);
      TEST_CHECK(cell->cuDepth == 2 && cell->lumaArea == pArea && cell->pus[0].lumaIntraMode == 18);
      TEST_CHECK(pcs.preFilterRec().planeBuf(COMPONENT_Y).at(static_cast<uint32_t>(x), static_cast<uint32_t>(y)) == Pel(77));
    }
  }
  const auto& pSlot = pcs.cuAtSlot(sharedId);
  TEST_CHECK(pcs.tbCoeffs(COMPONENT_Y, pSlot.rqt.nodes[0].tb[COMPONENT_Y]).at(0, 0) == TCoeff(99));

  makeSimpleCu(1, Area(64, 0, 64, 64), 0, 5, Pel(55), TCoeff(42));
  TEST_CHECK(pcs.cuAtLuma(Position(0, 0))->cuId == sharedId);
  TEST_CHECK(pcs.cuAtLuma(Position(0, 0))->pus[0].lumaIntraMode == 18);
  TEST_CHECK(pcs.cuAtLuma(Position(64, 0))->ctuRsAddr == 1);
  TEST_CHECK(pcs.cuAtLuma(Position(64, 0))->pus[0].lumaIntraMode == 5);
}

void testCtuTopBoundaryMpmRule()
{
  PictureCodingStructure pcs;
  pcs.initPicture(128, 128, 64, 3, 5, 2);

  CodingUnit aboveCu;
  aboveCu.cuId                = pcs.computeCuId(0, Position(0, 0));
  aboveCu.ctuRsAddr           = 0;
  aboveCu.sliceStartCtuTsAddr = 0;
  aboveCu.tileIdx             = 0;
  aboveCu.lumaArea            = Area(0, 0, 64, 64);
  aboveCu.cuDepth             = 1;
  aboveCu.numPUs              = 1;
  aboveCu.pus[0]              = { aboveCu.lumaArea, 26 };
  pcs.publishCuLeaf(aboveCu);

  CodingUnit leftCu;
  leftCu.cuId                = pcs.computeCuId(2, Position(0, 64));
  leftCu.ctuRsAddr           = 2;
  leftCu.sliceStartCtuTsAddr = 0;
  leftCu.tileIdx             = 0;
  leftCu.lumaArea            = Area(0, 64, 16, 16);
  leftCu.cuDepth             = 2;
  leftCu.numPUs              = 1;
  leftCu.pus[0]              = { leftCu.lumaArea, 10 };
  pcs.publishCuLeaf(leftCu);

  std::array<int32_t, 3> mpm{};
  deriveIntraLumaMPM(pcs, Position(16, 64), 0, 0, nullptr, mpm);
  TEST_CHECK(mpm[0] == 10 && mpm[1] == 1 && mpm[2] == 0);

  const uint32_t splitCtx = querySplitFlagContext(pcs, Position(16, 64), 0, 0, 0);
  TEST_CHECK(splitCtx == 2);
}

void testCabacEstimatorAndResetBits()
{
  auto sameCtx = [](const Ctx& a, const Ctx& b) -> bool
  {
    for (uint16_t i = 0; i < ContextSetCfg::NumberOfContexts; ++i)
    {
      if (a[i].rawState() != b[i].rawState())
      {
        return false;
      }
    }
    return true;
  };

  BitEstimator estA;
  BitEstimator estB;
  estA.init(nullptr);
  estB.init(nullptr);

  estA.getCtx().init(I_SLICE, 27);
  estB.load(estA);
  TEST_CHECK(sameCtx(estA.getCtx(), estB.getCtx()));

  estA.setBinCountingEnableFlag(true);
  estA.start();
  estA.encodeBin(1u, ContextSetCfg::SplitFlag(0));
  estA.encodeBin(0u, ContextSetCfg::IntraLumaPredMode(0));
  estA.encodeBinEP(1u);
  const UInt64 fracBeforeReset = estA.getEstFracBits();
  estA.resetBits();
  // resetBits must preserve the 15-bit fractional remainder
  TEST_CHECK(estA.getEstFracBits() == (fracBeforeReset & 32767u));

  estA.store(estB);
  TEST_CHECK(estB.getEstFracBits() == estA.getEstFracBits());
  TEST_CHECK(sameCtx(estB.getCtx(), estA.getCtx()));
}

void testBinEncoderVlcAndNalRoundtrip()
{
  OutputBitstream bs;
  bs.write(0x12345678u, 32u);
  bs.write(0xau, 4u);
  bs.write(0x12345678u, 32u);
  bs.writeAlignZero();
  const std::vector<uint8_t> expectedBytes{ 0x12, 0x34, 0x56, 0x78, 0xa1, 0x23, 0x45, 0x67, 0x80 };
  TEST_CHECK(bs.getByteStream() == expectedBytes);
  bs.clear();

  BinEncoder enc;
  enc.init(&bs);
  enc.getCtx().init(I_SLICE, 32);
  enc.start();
  enc.setBinCountingEnableFlag(true);
  enc.setBinsCoded(0);
  enc.encodeBin(1u, ContextSetCfg::SplitFlag(0));
  enc.encodeBinsEP(0x5u, 3);
  enc.encodeBinTrm(1u);
  enc.finish();
  bs.write(1u, 1u);
  bs.writeAlignZero();
  TEST_CHECK(bs.getByteStreamLength() > 0u);
  TEST_CHECK(enc.getBinsCoded() == 5u);

  VPSParams vps;
  SequenceParams sps;
  sps.picWidth  = 128;
  sps.picHeight = 128;
  sps.bitDepths.recon[CHANNEL_TYPE_LUMA]   = 8;
  sps.bitDepths.recon[CHANNEL_TYPE_CHROMA] = 8;
  PictureParams pps;

  OutputBitstream vlcBs;
  VLCWriter       vlc(&vlcBs);
  vlc.codeVPS(vps);
  const NalUnitPacket vpsPkt = writeNaluContent(NAL_UNIT_VPS, vlcBs.getByteStream());
  TEST_CHECK(vpsPkt.nalUnitData.size() >= 2u);
  TEST_CHECK((vpsPkt.nalUnitData[0] >> 1) == NAL_UNIT_VPS);

  vlcBs.clear();
  vlc.codeSPS(sps);
  const NalUnitPacket spsPkt = writeNaluContent(NAL_UNIT_SPS, vlcBs.getByteStream());
  TEST_CHECK((spsPkt.nalUnitData[0] >> 1) == NAL_UNIT_SPS);

  vlcBs.clear();
  vlc.codePPS(pps);
  const NalUnitPacket ppsPkt = writeNaluContent(NAL_UNIT_PPS, vlcBs.getByteStream());
  TEST_CHECK((ppsPkt.nalUnitData[0] >> 1) == NAL_UNIT_PPS);

  std::ostringstream annexB;
  const std::vector<UInt> sizes = writeAnnexB(annexB, { vpsPkt, spsPkt, ppsPkt });
  TEST_CHECK(sizes.size() == 3u);
  TEST_CHECK(!annexB.str().empty());
}

void verifyEncLibDeterminism(const EncCfg& cfg)
{
  constexpr UInt w = 64;
  constexpr UInt h = 64;
  constexpr UInt cw = w >> 1;
  constexpr UInt ch = h >> 1;

  std::vector<Pel> yBuf(w * h);
  std::vector<Pel> uBuf(cw * ch);
  std::vector<Pel> vBuf(cw * ch);
  for (UInt y = 0; y < h; ++y)
  {
    for (UInt x = 0; x < w; ++x)
    {
      yBuf[y * w + x] = static_cast<Pel>(((x % 8 == 0) || (y % 8 == 0)) ? 220 : (40 + ((x + y) & 63)));
    }
  }
  std::fill(uBuf.begin(), uBuf.end(), Pel(120));
  std::fill(vBuf.begin(), vBuf.end(), Pel(140));

  const std::array<CPelBuf, MAX_NUM_COMPONENT> orgViews = {
    CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), w, h),
    CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
  };

  auto runEncode = [&]() -> std::pair<std::string, std::vector<Pel>>
  {
    EncLib      encoder;
    std::string errMsg;
    TEST_CHECK(encoder.init(cfg, &errMsg));

    std::ostringstream bsStream;
    std::vector<Pel>   allRec;
    for (Int poc = 0; poc < 2; ++poc)
    {
      std::vector<NalUnitPacket> au;
      Picture                    rec;
      EncFrameStats              stats;
      encoder.encodePicture(poc, orgViews, au, rec, &stats);
      TEST_CHECK(stats.poc == poc);
      TEST_CHECK(stats.bits > 0u);
      TEST_CHECK(poc == 0 ? stats.nalUnitType == NAL_UNIT_CODED_SLICE_IDR_W_RADL
                          : stats.nalUnitType == NAL_UNIT_CODED_SLICE_CRA);
      TEST_CHECK(au.size() == 4u); // VPS + SPS + PPS + slice NALU
      writeAnnexB(bsStream, au);

      const CPelBuf ry = rec.recBuf(COMPONENT_Y);
      for (UInt y = 0; y < ry.height; ++y)
      {
        const Pel* r = ry.row(y);
        allRec.insert(allRec.end(), r, r + ry.width);
      }
    }
    encoder.destroy();
    return { bsStream.str(), allRec };
  };

  const auto run1 = runEncode();
  const auto run2 = runEncode();
  TEST_CHECK(!run1.first.empty());
  TEST_CHECK(run1.first == run2.first);
  TEST_CHECK(run1.second == run2.second);
}

void testStandaloneEncLibDeterminism()
{
  EncCfg cfg;
  cfg.sourceWidth       = 64;
  cfg.sourceHeight      = 64;
  cfg.framesToBeEncoded = 2;
  cfg.qp                = 32;
  verifyEncLibDeterminism(cfg);
}

void testNonDefaultCuTuGeometryEncode()
{
  EncCfg cfg;
  cfg.sourceWidth            = 64;
  cfg.sourceHeight           = 64;
  cfg.framesToBeEncoded      = 2;
  cfg.qp                     = 32;
  cfg.maxPartitionDepth      = 3;
  cfg.quadtreeTULog2MinSize  = 3;
  cfg.quadtreeTULog2MaxSize  = 5;
  cfg.quadtreeTUMaxDepthIntra = 2;
  cfg.quadtreeTUMaxDepthInter = 2;
  verifyEncLibDeterminism(cfg);
}

std::string resolveIntraMainCfgPath()
{
  const std::string filePath = __FILE__;
  const size_t      pos      = filePath.rfind("source/App/ModelTests/ModelTests.cpp");
  if (pos != std::string::npos)
  {
    return filePath.substr(0, pos) + "cfg/encoder_intra_main.cfg";
  }
  return "cfg/encoder_intra_main.cfg";
}

void testEncAppCfgScopeValidation()
{
  auto parseArgs = [](const std::vector<std::string>& args, EncAppOptions& opts, std::string& errMsg) -> bool
  {
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    argv.push_back("EncApp");
    for (const std::string& s : args)
    {
      argv.push_back(s.c_str());
    }
    return parseEncAppArgs(static_cast<int>(argv.size()), argv.data(), opts, errMsg);
  };

  const std::string cfgPath = resolveIntraMainCfgPath();
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1" }, opts, errMsg));
  }

  // Accepted harmless Inter-only / sequence-metadata keys and disabled out-of-scope flags
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1",
                      "--FastSearch=1", "--SearchRange=64", "--HadamardME=1",
                      "--FEN=1", "--FDM=1", "--LastValidFrame=99",
                      "--SliceMode=0", "--TileUniformSpacing=0", "--NumTileColumnsMinus1=0",
                      "--WaveFrontSynchro=0", "--ScalingList=0", "--PCMEnabledFlag=0",
                      "--TransquantBypassEnable=0", "--MaxDeltaQP=0", "--DeblockingFilterMetric=0" },
                    opts, errMsg));
  }

  // Valid non-default HEVC CU/TU geometry combination (minCU=16, minTU=8) and even conformance padding (66x66)
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1",
                           "--MaxPartitionDepth=3", "--QuadtreeTULog2MinSize=3", "--QuadtreeTULog2MaxSize=5",
                           "--QuadtreeTUMaxDepthIntra=2", "--QuadtreeTUMaxDepthInter=2" },
                         opts, errMsg));
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "66", "-hgt", "66", "-f", "1",
                           "--ConformanceWindowMode=1" },
                         opts, errMsg));
    TEST_CHECK(opts.enc.sourceWidth == 72 && opts.enc.sourceHeight == 72);
    TEST_CHECK(opts.enc.confWinRight == 6 && opts.enc.confWinBottom == 6);
  }

  // Rejected odd dimensions for 4:2:0 even when ConformanceWindowMode=1
  for (const auto& [wStr, hStr] : std::vector<std::pair<std::string, std::string>>{ { "65", "64" }, { "64", "65" }, { "65", "65" } })
  {
    EncAppOptions opts;
    std::string   errMsg;
    const bool    ok = parseArgs(
      { "-c", cfgPath, "-i", "dummy.yuv", "-wdt", wStr, "-hgt", hStr, "-f", "1", "--ConformanceWindowMode=1" },
      opts, errMsg);
    TEST_CHECK(!ok);
    TEST_CHECK(!errMsg.empty());
  }

  // Rejected enabled out-of-scope options, invalid CU/TU geometry, out-of-range parameters, and unknown keys
  const std::vector<std::string> invalidOpts = {
    "--ScalingList=1",
    "--PCMEnabledFlag=1",
    "--TransquantBypassEnable=1",
    "--MaxDeltaQP=1",
    "--DeblockingFilterMetric=1",
    "--GOPSize=4",
    "--IntraPeriod=32",
    "--InternalBitDepth=10",
    "--Profile=main10",
    "--ConformanceWindowMode=2",
    "--DecodingRefreshType=3",
    "--QP=52",
    "--MaxCUWidth=32",
    "--MaxCUHeight=32",
    "--MaxCUWidth=0",
    "--MaxCUWidth=-64",
    "--MaxPartitionDepth=0",
    "--MaxPartitionDepth=5",
    "--QuadtreeTULog2MinSize=1",
    "--QuadtreeTULog2MinSize=3",
    "--QuadtreeTULog2MaxSize=6",
    "--QuadtreeTULog2MaxSize=1",
    "--QuadtreeTUMaxDepthIntra=0",
    "--QuadtreeTUMaxDepthIntra=6",
    "--QuadtreeTUMaxDepthInter=0",
    "--TransformSkipLog2MaxSize=3",
    "--UnknownOptionFoo=1",
    "--QP=4294967328",
    "--SAOEncodingRate=nan",
    "--SAOEncodingRate=inf",
    "--SAOEncodingRate=-0.5",
    "--FrameRate=0",
    "--LoopFilterBetaOffset_div2=7",
    "--LoopFilterTcOffset_div2=-7",
  };
  for (const std::string& opt : invalidOpts)
  {
    EncAppOptions opts;
    std::string   errMsg;
    const bool    ok = parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1", opt },
                                 opts, errMsg);
    TEST_CHECK(!ok);
    TEST_CHECK(!errMsg.empty());
  }

  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1", "--mode=exact" },
                         opts, errMsg));
    TEST_CHECK(opts.enc.mode == EncMode::Exact);
  }
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1", "--mode=fast" },
                         opts, errMsg));
    TEST_CHECK(opts.enc.mode == EncMode::Fast);
  }
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1", "--mode=invalid" },
                          opts, errMsg));
    TEST_CHECK(!errMsg.empty());
  }

  // Short flag parse failure populates non-empty diagnostic
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1", "-q", "abc" },
                          opts, errMsg));
    TEST_CHECK(!errMsg.empty());
  }

  // Table-driven descriptor coverage: all 12 short flags, zero-allowed/ignored keys, unknown flag rejection
  {
    EncAppOptions opts;
    std::string   errMsg;
    TEST_CHECK(parseArgs({ "-i", "clip.yuv", "-b", "out.bin", "-o", "rec.yuv",
                           "-wdt", "64", "-hgt", "64", "-fr", "60", "-fs", "2",
                           "-f", "3", "-q", "27", "-ip", "1", "-dr", "2", "-g", "1",
                           "--NumTileColumnsMinus1=0", "--PCMEnabledFlag=0",
                           "--FastSearch=1", "--SliceArgument=100" },
                         opts, errMsg));
    TEST_CHECK(opts.inputFile == "clip.yuv");
    TEST_CHECK(opts.bitstreamFile == "out.bin");
    TEST_CHECK(opts.reconFile == "rec.yuv");
    TEST_CHECK(opts.inputWidth == 64);
    TEST_CHECK(opts.inputHeight == 64);
    TEST_CHECK(opts.enc.frameRate == 60);
    TEST_CHECK(opts.frameSkip == 2);
    TEST_CHECK(opts.enc.framesToBeEncoded == 3);
    TEST_CHECK(opts.enc.qp == 27);
    TEST_CHECK(opts.enc.intraPeriod == 1);
    TEST_CHECK(opts.enc.decodingRefreshType == 2);
    TEST_CHECK(opts.enc.gopSize == 1);

    TEST_CHECK(!parseArgs({ "-i", "clip.yuv", "-wdt", "64", "-hgt", "64", "-z", "1" }, opts, errMsg));
    TEST_CHECK(!errMsg.empty());
  }

  // Tiles, WPP & Multi-Slice validation rules
  {
    EncAppOptions opts;
    std::string   errMsg;
    // Valid 2x2 uniform tiles on 512x256
    TEST_CHECK(parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "512", "-hgt", "256", "-f", "1",
                           "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1" },
                         opts, errMsg));
    // Rejected: Tiles + WPP combined
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "512", "-hgt", "256", "-f", "1",
                            "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--WaveFrontSynchro=1" },
                          opts, errMsg));
    // Rejected: tile column width < 256 px (64x64 w/ 2 columns -> 0 CTUs < 4)
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "64", "-hgt", "64", "-f", "1",
                            "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1" },
                          opts, errMsg));
    // Rejected: unsupported SliceMode=2 and SliceMode=1 w/ SliceArgument=0
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "256", "-hgt", "256", "-f", "1",
                            "--SliceMode=2", "--SliceArgument=500" },
                          opts, errMsg));
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "256", "-hgt", "256", "-f", "1",
                            "--SliceMode=1", "--SliceArgument=0" },
                          opts, errMsg));
    // Rejected: non-uniform TileColumnWidthArray count mismatch
    TEST_CHECK(!parseArgs({ "-c", cfgPath, "-i", "dummy.yuv", "-wdt", "512", "-hgt", "256", "-f", "1",
                            "--TileUniformSpacing=0", "--NumTileColumnsMinus1=1", "--TileColumnWidthArray=2 3" },
                          opts, errMsg));
  }
}

void testEncLibInitReleaseValidation()
{
  auto makeValidCfg = []() -> EncCfg
  {
    EncCfg cfg;
    cfg.sourceWidth       = 64;
    cfg.sourceHeight      = 64;
    cfg.framesToBeEncoded = 1;
    cfg.qp                = 32;
    return cfg;
  };

  auto expectRejected = [&](const std::function<void(EncCfg&)>& mutate)
  {
    EncCfg      cfg = makeValidCfg();
    mutate(cfg);
    std::string errMsg;
    TEST_CHECK(!validateEncCfg(cfg, errMsg));
    TEST_CHECK(!errMsg.empty());

    EncLib      enc;
    std::string initErr;
    TEST_CHECK(!enc.init(cfg, &initErr));
    TEST_CHECK(initErr == errMsg);
  };

  expectRejected([](EncCfg& c) { c.internalBitDepth = 10; });
  expectRejected([](EncCfg& c) { c.gopSize = 4; });
  expectRejected([](EncCfg& c) { c.intraPeriod = 32; });
  expectRejected([](EncCfg& c) { c.profile = "main10"; });
  expectRejected([](EncCfg& c) { c.sourceWidth = 0; });
  expectRejected([](EncCfg& c) { c.sourceHeight = 65; });
  expectRejected([](EncCfg& c) { c.sourceWidth = 66; }); // not multiple of minMult=8
  expectRejected([](EncCfg& c) { c.confWinRight = -2; });
  expectRejected([](EncCfg& c) { c.confWinRight = 3; });
  expectRejected([](EncCfg& c) { c.confWinLeft = 32; c.confWinRight = 32; }); // >= sourceWidth
  expectRejected([](EncCfg& c) { c.framesToBeEncoded = 0; });
  expectRejected([](EncCfg& c) { c.frameRate = 0; });
  expectRejected([](EncCfg& c) { c.qp = -1; });
  expectRejected([](EncCfg& c) { c.qp = 52; });
  expectRejected([](EncCfg& c) { c.loopFilterBetaOffsetDiv2 = 7; });
  expectRejected([](EncCfg& c) { c.loopFilterTcOffsetDiv2 = -7; });
  expectRejected([](EncCfg& c) { c.saoEncodingRate = -0.1; });
  expectRejected([](EncCfg& c) { c.saoEncodingRateChroma = std::numeric_limits<Double>::quiet_NaN(); });
  expectRejected([](EncCfg& c) { c.saoEncodingRate = std::numeric_limits<Double>::infinity(); });
  expectRejected([](EncCfg& c) { c.decodingRefreshType = 3; });
  expectRejected([](EncCfg& c) { c.maxCUWidth = 32; });
  expectRejected([](EncCfg& c) { c.maxCUHeight = 32; });
  expectRejected([](EncCfg& c) { c.maxPartitionDepth = 0; });
  expectRejected([](EncCfg& c) { c.maxPartitionDepth = 5; });
  expectRejected([](EncCfg& c) { c.quadtreeTULog2MinSize = 1; });
  expectRejected([](EncCfg& c) { c.quadtreeTULog2MinSize = 3; }); // not < log2(MinCU=8)=3
  expectRejected([](EncCfg& c) { c.quadtreeTULog2MinSize = 3; c.quadtreeTULog2MaxSize = 2; c.maxPartitionDepth = 3; });
  expectRejected([](EncCfg& c) { c.quadtreeTULog2MaxSize = 6; });
  expectRejected([](EncCfg& c) { c.quadtreeTUMaxDepthIntra = 0; });
  expectRejected([](EncCfg& c) { c.quadtreeTUMaxDepthIntra = 6; });
  expectRejected([](EncCfg& c) { c.quadtreeTUMaxDepthInter = 6; });
  expectRejected([](EncCfg& c) { c.log2MaxTransformSkipBlockSize = 3; });
  expectRejected([](EncCfg& c) { c.mode = static_cast<EncMode>(99); });
  expectRejected([](EncCfg& c) { c.mode = EncMode::Fast; c.fastRmdMode = static_cast<FastRmdMode>(2); });
  expectRejected([](EncCfg& c) { c.mode = EncMode::Fast; c.fastQuantMode = static_cast<FastQuantMode>(2); });
  expectRejected([](EncCfg& c) { c.level = "1"; c.sourceWidth = 512; c.sourceHeight = 256; c.frameRate = 1; });
  expectRejected([](EncCfg& c) { c.level = "1.0"; c.sourceWidth = 576; c.frameRate = 15; });
  expectRejected([](EncCfg& c) { c.level = "1"; c.sourceWidth = c.sourceHeight = 192; c.frameRate = 16; });
  expectRejected([](EncCfg& c) { c.level = "8.5"; });
  expectRejected([](EncCfg& c) { c.level = "garbage"; });
  expectRejected([](EncCfg& c) { c.level = ""; });
  expectRejected([](EncCfg& c) { c.tmvpModeId = -1; });
  expectRejected([](EncCfg& c) { c.tmvpModeId = 3; });

  EncCfg levelOne = makeValidCfg();
  levelOne.level = "1";
  levelOne.sourceWidth = levelOne.sourceHeight = 192;
  levelOne.frameRate = 15;
  std::string levelError;
  TEST_CHECK(validateEncCfg(levelOne, levelError));

  for (const char* validLvl : { "none", "NONE", "0", "4.1", "5.1" })
  {
    EncCfg cfg = makeValidCfg();
    cfg.level  = validLvl;
    std::string errMsg;
    TEST_CHECK(validateEncCfg(cfg, errMsg));
  }
  for (Int validTmvp : { 0, 1, 2 })
  {
    EncCfg cfg     = makeValidCfg();
    cfg.tmvpModeId = validTmvp;
    EncLib encoder;
    TEST_CHECK(encoder.init(cfg));
    TEST_CHECK(encoder.sps().spsTemporalMVPEnabled == (validTmvp != 0));
  }

  // After a rejected init(), re-initializing with valid cfg succeeds and stays deterministic.
  const EncCfg validCfg = makeValidCfg();
  const UInt   w        = static_cast<UInt>(validCfg.sourceWidth);
  const UInt   h        = static_cast<UInt>(validCfg.sourceHeight);
  const UInt   cw       = w / 2u;
  const UInt   ch       = h / 2u;
  std::vector<Pel> yBuf(w * h, Pel(96));
  std::vector<Pel> uBuf(cw * ch, Pel(128));
  std::vector<Pel> vBuf(cw * ch, Pel(128));
  for (UInt i = 0; i < w * h; ++i)
  {
    yBuf[i] = static_cast<Pel>((40 + (i * 7)) % 220);
  }
  const std::array<CPelBuf, MAX_NUM_COMPONENT> orgViews = {
    CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), w, h),
    CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
  };

  EncLib reused;
  EncCfg badCfg = validCfg;
  badCfg.internalBitDepth = 10;
  std::string err;
  TEST_CHECK(!reused.init(badCfg, &err));
  TEST_CHECK(!err.empty());
  TEST_CHECK(reused.init(validCfg, &err));
  TEST_CHECK(err.empty());

  EncLib fresh;
  TEST_CHECK(fresh.init(validCfg));

  std::vector<NalUnitPacket> auA, auB;
  Picture                    recA, recB;
  reused.encodePicture(0, orgViews, auA, recA);
  fresh.encodePicture(0, orgViews, auB, recB);

  std::ostringstream bsA, bsB;
  writeAnnexB(bsA, auA);
  writeAnnexB(bsB, auB);
  TEST_CHECK(!bsA.str().empty() && bsA.str() == bsB.str());
}

void testConcurrentEncLibMultiThread()
{
  TEST_CHECK(g_aucConvertToBit[4] == 0 && g_aucConvertToBit[64] == 4);
  const UInt* diag4x4 = getScanOrder(SCAN_GROUPED_4x4, SCAN_DIAG, 2u, 2u);
  TEST_CHECK(diag4x4[0] == 0u && diag4x4[1] == 4u && diag4x4[15] == 15u);

  EncCfg cfg;
  cfg.sourceWidth       = 64;
  cfg.sourceHeight      = 64;
  cfg.framesToBeEncoded = 2;
  cfg.qp                = 27;

  const UInt w  = 64;
  const UInt h  = 64;
  const UInt cw = w >> 1;
  const UInt ch = h >> 1;
  std::vector<Pel> yBuf(w * h);
  std::vector<Pel> uBuf(cw * ch, Pel(120));
  std::vector<Pel> vBuf(cw * ch, Pel(140));
  for (UInt y = 0; y < h; ++y)
  {
    for (UInt x = 0; x < w; ++x)
    {
      yBuf[y * w + x] = static_cast<Pel>(32 + ((x * 5 + y * 3) % 192));
    }
  }
  const std::array<CPelBuf, MAX_NUM_COMPONENT> orgViews = {
    CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), w, h),
    CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
  };

  auto runWorker = [&]() -> std::pair<std::string, std::vector<Pel>>
  {
    EncLib enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));
    std::ostringstream bs;
    std::vector<Pel>   recY;
    for (Int poc = 0; poc < 2; ++poc)
    {
      std::vector<NalUnitPacket> au;
      Picture                    rec;
      enc.encodePicture(poc, orgViews, au, rec);
      writeAnnexB(bs, au);
      const CPelBuf ry = rec.recBuf(COMPONENT_Y);
      for (UInt y = 0; y < ry.height; ++y)
      {
        const Pel* r = ry.row(y);
        recY.insert(recY.end(), r, r + ry.width);
      }
    }
    enc.destroy();
    return { bs.str(), recY };
  };

  const auto [refBs, refRec] = runWorker();
  TEST_CHECK(!refBs.empty() && !refRec.empty());

  constexpr int                            kThreads = 4;
  std::atomic<int>                         ready{ 0 };
  std::atomic<bool>                        go{ false };
  std::vector<std::string>                 threadBs(kThreads);
  std::vector<std::vector<Pel>>            threadRec(kThreads);
  std::vector<std::thread>                 workers;
  workers.reserve(kThreads);

  for (int t = 0; t < kThreads; ++t)
  {
    workers.emplace_back([&, t]() {
      ready.fetch_add(1, std::memory_order_release);
      while (!go.load(std::memory_order_acquire))
      {
      }
      auto res       = runWorker();
      threadBs[t]    = std::move(res.first);
      threadRec[t]   = std::move(res.second);
    });
  }
  while (ready.load(std::memory_order_acquire) < kThreads)
  {
  }
  go.store(true, std::memory_order_release);
  for (auto& wThread : workers)
  {
    wThread.join();
  }

  for (int t = 0; t < kThreads; ++t)
  {
    TEST_CHECK(threadBs[t] == refBs);
    TEST_CHECK(threadRec[t] == refRec);
  }
}

void testFlatEncCuDeterminismAndBitWidthInvariants()
{
  auto runFlatCase = [](Int w, Int h, Int confRight, Int confBottom, Int qp, UInt maxPartDepth, UInt tuLog2Max, Int frames)
  {
    EncCfg cfg;
    cfg.mode                    = EncMode::Fast;
    cfg.sourceWidth             = w + confRight;
    cfg.sourceHeight            = h + confBottom;
    cfg.confWinRight            = confRight;
    cfg.confWinBottom           = confBottom;
    cfg.framesToBeEncoded       = frames;
    cfg.qp                      = qp;
    cfg.maxPartitionDepth       = maxPartDepth;
    cfg.quadtreeTULog2MaxSize   = tuLog2Max;
    cfg.quadtreeTUMaxDepthIntra = 3;

    const UInt       cw = static_cast<UInt>(w) / 2u;
    const UInt       ch = static_cast<UInt>(h) / 2u;
    std::vector<Pel> yBuf(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<Pel> uBuf(cw * ch);
    std::vector<Pel> vBuf(cw * ch);

    auto runOnce = [&](std::vector<std::vector<uint8_t>>& outNalBytes, std::vector<Pel>& outY)
    {
      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      TEST_CHECK(enc.sps().quadtreeTUMaxDepthIntra == 1u);

      for (Int poc = 0; poc < frames; ++poc)
      {
        for (Int y = 0; y < h; ++y)
        {
          for (Int x = 0; x < w; ++x)
          {
            const Int edge = (((x / 8) + (y / 8) + poc) & 1) ? 235 : 16;
            const Int grad = (x * 11 + y * 5 + poc * 29) & 0xFF;
            yBuf[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
              static_cast<Pel>((edge + (grad >> 2)) & 0xFF);
          }
        }
        std::fill(uBuf.begin(), uBuf.end(), static_cast<Pel>((96 + poc * 23) & 0xFF));
        std::fill(vBuf.begin(), vBuf.end(), static_cast<Pel>((160 - poc * 17) & 0xFF));

        const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
          CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
          CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
          CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
        };
        std::vector<NalUnitPacket> au;
        Picture                    rec;
        EncFrameStats              stats;
        enc.encodePicture(poc, org, au, rec, &stats);
        TEST_CHECK(!au.empty());
        TEST_CHECK(stats.bits > 0u);
        for (const auto& pkt : au)
        {
          outNalBytes.push_back(pkt.nalUnitData);
        }
        const CPelBuf recY = rec.recBuf(COMPONENT_Y);
        for (UInt y = 0; y < recY.height; ++y)
        {
          const Pel* row = recY.row(y);
          outY.insert(outY.end(), row, row + recY.width);
        }
      }
      enc.destroy();
    };

    std::vector<std::vector<uint8_t>> nalsA, nalsB;
    std::vector<Pel>                  recA, recB;
    runOnce(nalsA, recA);
    runOnce(nalsB, recB);
    TEST_CHECK(nalsA == nalsB);
    TEST_CHECK(recA == recB);
  };

  runFlatCase(64, 64, 0, 0, 0, 4, 5, 2);
  runFlatCase(64, 64, 0, 0, 22, 4, 5, 1);
  runFlatCase(64, 64, 0, 0, 32, 3, 5, 1);
  runFlatCase(64, 64, 0, 0, 51, 4, 3, 1);
  runFlatCase(66, 66, 6, 6, 27, 4, 5, 1);
  runFlatCase(48, 48, 16, 16, 37, 2, 4, 1);
}

void testFixedPointRdCostTables()
{
  for (Int qp = 0; qp <= 51; ++qp)
  {
    const double dLambda = 0.57 * std::pow(2.0, (static_cast<double>(qp) - 12.0) / 3.0);
    const long long refLambdaQ16 = std::llround(dLambda * 65536.0);
    const long long refSqrtQ12   = std::llround(std::sqrt(dLambda) * 4096.0);
    const Int       qpc          = getScaledChromaQP(qp, CHROMA_420);
    const double    weight       = std::pow(2.0, static_cast<double>(qp - qpc) / 3.0);
    const long long refWeightQ12 = std::llround(weight * 4096.0);

    const long long gotLambda = static_cast<long long>(FixedPointRdCost::lambdaQ16(qp));
    const long long gotSqrt   = static_cast<long long>(FixedPointRdCost::sqrtLambdaQ12(qp));
    const long long gotWeight = static_cast<long long>(FixedPointRdCost::chromaWeightQ12(qp));
    TEST_CHECK(std::llabs(gotLambda - refLambdaQ16) <= 1);
    TEST_CHECK(std::llabs(gotSqrt - refSqrtQ12) <= 1);
    TEST_CHECK(std::llabs(gotWeight - refWeightQ12) <= 1);
  }

  // Worst-case 64-bit CTU RD cost bound check
  const uint64_t worstCost = FixedPointRdCost::calcRdCostQ16(200000u, 800000000u, 51);
  TEST_CHECK(worstCost < FixedPointRdCost::kMaxCost);
  TEST_CHECK(worstCost > (static_cast<uint64_t>(800000000u) << FixedPointRdCost::kLambdaShift));

  // Verify weighted SSE matches RdCost::calcDistPart within +/-1 across sample QPs
  std::array<Pel, 64> origData{};
  std::array<Pel, 64> curData{};
  for (size_t i = 0; i < 64; ++i)
  {
    origData[i] = static_cast<Pel>((i * 19u + 13u) & 0xFFu);
    curData[i]  = static_cast<Pel>((i * 17u + 31u) & 0xFFu);
  }
  const CPelBuf origBuf(origData.data(), 8, 8, 8);
  const CPelBuf curBuf(curData.data(), 8, 8, 8);
  const BitDepths bitDepths{};

  for (Int qp : { 0, 22, 29, 30, 32, 37, 45, 51 })
  {
    const Int    qpc    = getScaledChromaQP(qp, CHROMA_420);
    const double weight = std::pow(2.0, static_cast<double>(qp - qpc) / 3.0);
    RdCost       refRd;
    refRd.setLambda(0.57 * std::pow(2.0, (static_cast<double>(qp) - 12.0) / 3.0), bitDepths);
    refRd.setDistortionWeight(COMPONENT_Y, 1.0);
    refRd.setDistortionWeight(COMPONENT_Cb, weight);
    refRd.setDistortionWeight(COMPONENT_Cr, weight);

    for (ComponentID comp : { COMPONENT_Y, COMPONENT_Cb, COMPONENT_Cr })
    {
      const Distortion refDist = refRd.calcDistPart(8, curBuf, origBuf, comp);
      const Distortion fixDist = FixedPointRdCost::calcWeightedSse(8, curBuf, origBuf, comp, qp);
      const long long  diff    = static_cast<long long>(fixDist) - static_cast<long long>(refDist);
      const long long  tol     = (comp == COMPONENT_Y) ? 0 : std::max<long long>(1, static_cast<long long>(refDist) / 2048);
      TEST_CHECK(std::llabs(diff) <= tol);
    }
  }
}

void testFixedPointQuantIntRdoqAndQp0Ubsan()
{
  // 1. Verify rem-invariant integer RDOQ & SDH constants match HM formulas for all rem in [0..5], per in [0..8]
  for (Int rem = 0; rem < SCALING_LIST_REM_NUM; ++rem)
  {
    for (Int per = 0; per <= 8; ++per)
    {
      const Int qp = 6 * per + rem;
      if (qp > 51)
      {
        continue;
      }
      const double dLam = 0.57 * std::pow(2.0, (static_cast<double>(qp) - 12.0) / 3.0);
      const double qs   = static_cast<double>(g_quantScales[rem]);
      const double iqs  = static_cast<double>(g_invQuantScales[rem]);
      const long long refLam = std::llround((dLam * qs * qs) / std::ldexp(1.0, 12 + 2 * per));
      const long long refSdh = static_cast<long long>(iqs * iqs * std::ldexp(1.0, 2 * per) / dLam / 16.0 + 0.5);
      TEST_CHECK(std::llabs(static_cast<long long>(FixedPointQuantConst::kRdoqLambdaPerBit[static_cast<size_t>(rem)]) - refLam) <= 1);
      TEST_CHECK(std::llabs(FixedPointQuantConst::kSdhRdFactor[static_cast<size_t>(rem)] - refSdh) <= 1);
    }
  }

  // 2. Test all-zero residual early exit in quantIntRdoq
  {
    StaticRateTable rateTable;
    rateTable.initForIntraQp(32);

    std::array<TCoeff, 64> zeroSrc{};
    std::array<TCoeff, 64> dst{};
    dst.fill(99);
    TuQuantParams params;
    params.compID        = COMPONENT_Y;
    params.log2TrSize    = 3;
    params.channelBitDepth = 8;
    params.maxLog2TrDynamicRange = 15;
    params.signDataHiding = true;
    getTUEntropyCodingParameters(params.codingParameters, 8, 8, COMPONENT_Y, SCAN_DIAG, false);
    const QpParam qpParam(32, CHANNEL_TYPE_LUMA, 0, 0, CHROMA_420);

    TCoeff absSum = 123;
    quantIntRdoq(params, rateTable, CCoeffBuf(zeroSrc.data(), 8, 8, 8), CoeffBuf(dst.data(), 8, 8, 8),
                     absSum, qpParam);
    TEST_CHECK(absSum == 0);
    for (TCoeff c : dst)
    {
      TEST_CHECK(c == 0);
    }
  }

  // 3. Direct quantIntRdoq unit test on non-zero residuals at QP=0 and QP=51 (SDH on/off, TS on/off)
  {
    TrQuant trQuant;
    trQuant.init(32, false, false, false, false);
    BitDepths bd{};
    const Int maxDyn[MAX_NUM_CHANNEL_TYPE] = { 15, 15 };
    trQuant.setFlatScalingList(maxDyn, bd);

    std::array<Pel, 16> resiData{};
    for (size_t i = 0; i < 16; ++i)
    {
      const size_t x = i & 3u;
      const size_t y = i >> 2u;
      resiData[i]    = (((x + y) & 1u) != 0u) ? Pel(255) : Pel(-255);
    }

    for (Int qp : { 0, 22, 32, 51 })
    {
      StaticRateTable rateTable;
      rateTable.initForIntraQp(qp);
      const QpParam qpParam(qp, CHANNEL_TYPE_LUMA, 0, 0, CHROMA_420);

      for (bool useTs : { false, true })
      {
        for (bool useSdh : { true, false })
        {
          TuQuantParams params;
          params.compID                = COMPONENT_Y;
          params.log2TrSize            = 2;
          params.channelBitDepth       = 8;
          params.maxLog2TrDynamicRange = 15;
          params.useTransformSkip      = useTs;
          params.useDst                = true;
          params.rotateResidual        = useTs;
          params.signDataHiding        = useSdh;
          getTUEntropyCodingParameters(params.codingParameters, 4, 4, COMPONENT_Y, SCAN_DIAG, useTs);

          std::array<TCoeff, 16> coeffA{};
          std::array<TCoeff, 16> coeffB{};
          TCoeff                 sumA = 0;
          TCoeff                 sumB = 0;
          trQuant.forwardBlockFixedPoint(params, rateTable, CPelBuf(resiData.data(), 4, 4, 4),
                                    CoeffBuf(coeffA.data(), 4, 4, 4), sumA, qpParam);
          auto original = rateTable;
          original.blockCbpBits = original.quantCbpBits;
          trQuant.forwardBlockFixedPoint(params, original, CPelBuf(resiData.data(), 4, 4, 4),
                                    CoeffBuf(coeffB.data(), 4, 4, 4), sumB, qpParam);
          TEST_CHECK(sumA == sumB);
          TEST_CHECK(coeffA == coeffB);
          for (TCoeff c : coeffA)
          {
            TEST_CHECK(c >= -32768 && c <= 32767);
          }
        }
      }
    }
  }

  // 4. End-to-end 8-bit 0/255 checkerboard at QP=0 and QP=51 through Exact(useRDOQ=false -> Quant.cpp:264) and Fast
  for (EncMode mode : { EncMode::Exact, EncMode::Fast })
  {
    for (Int qp : { 0, 51 })
    {
      EncCfg cfg;
      cfg.mode                    = mode;
      cfg.sourceWidth             = 64;
      cfg.sourceHeight            = 64;
      cfg.framesToBeEncoded       = 1;
      cfg.qp                      = qp;
      cfg.useRDOQ                 = false;
      cfg.useRDOQTS               = false;
      cfg.useSignDataHiding       = true;
      cfg.maxPartitionDepth       = 4;
      cfg.quadtreeTULog2MaxSize   = 5;
      cfg.quadtreeTUMaxDepthIntra = 1;

      std::vector<Pel> yBuf(64u * 64u);
      std::vector<Pel> uBuf(32u * 32u, 128);
      std::vector<Pel> vBuf(32u * 32u, 128);
      for (UInt y = 0; y < 64u; ++y)
      {
        for (UInt x = 0; x < 64u; ++x)
        {
          yBuf[y * 64u + x] = (((x / 4u) + (y / 4u)) & 1u) ? Pel(255) : Pel(0);
        }
      }

      const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
        CPelBuf(yBuf.data(), 64, 64u, 64u),
        CPelBuf(uBuf.data(), 32, 32u, 32u),
        CPelBuf(vBuf.data(), 32, 32u, 32u),
      };

      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      std::vector<NalUnitPacket> au;
      Picture                    rec;
      EncFrameStats              stats;
      enc.encodePicture(0, org, au, rec, &stats);
      TEST_CHECK(!au.empty());
      TEST_CHECK(stats.bits > 0u);
      enc.destroy();
    }
  }
}

void testHeaderRateTable()
{
  // 6-anchor LUT: {12, 22, 27, 32, 37, 45}. Middle 4 match the frozen Cloud fixture exactly;
  // outer two (QP 12, 45) are probability-extrapolated pairs clamped to p0 in [0.01, 0.99].
  constexpr Int kAnchors[6] = { 12, 22, 27, 32, 37, 45 };
  constexpr int32_t expected[6][24] = {
    {  43378,  24108,  84167,   8727,  97030,   6497,  18645,  52999,  39722,  26707,  18293,  53736,
      120285,   3866, 217706,    475,  52614,  18833, 217706,    475,  11619,  72031,   6646,  96032 },
    {  33359,  32185,  58900,  16037,  88540,   7888,  35113,  30534,  45443,  22783,  11514,  72409,
       67709,  12897, 112402,   4602,  31748,  33811,  56917,  16862,   9871,  78897,   4164, 116920 },
    {  29047,  36807,  50005,  20164,  84806,   8599,  46158,  22345,  48586,  20937,   8458,  85520,
       54030,  18155,  76410,  10468,  23986,  43562,  23469,  44356,   9021,  82745,   2970, 132305 },
    {  19149,  51974,  43513,  24019,  80271,   9558,  55370,  17540,  51673,  19300,   6125,  99637,
       46627,  22065,  60855,  15269,  19582,  51120,  31192,  34398,   8353,  86057,   2099, 148271 },
    {  14874,  61908,  37827,  28199,  77477,  10207,  64400,  13985,  54876,  17764,   4826, 110270,
       37997,  28060,  48888,  20769,  15935,  59151,  24485,  42817,   6973,  93920,   1180, 175057 },
    {   8748,  84063,  29949,  35766,  73325,  11265,  83810,   8800,  60500,  15405,   2819, 134700,
       26811,  39585,  34427,  31165,  10630,  75763,  15410,  60488,   4846, 110081,    475, 217706 },
  };
  StaticRateTable rt;
  for (Int qp = 0; qp <= 51; ++qp)
  {
    rt.initForIntraQp(qp);
    const std::array<int32_t, 2> actual[] = {
      rt.splitFlagBits[0], rt.splitFlagBits[1], rt.splitFlagBits[2], rt.partSizeBits,
      rt.intraLumaPredModeBits, rt.intraChromaPredModeBits, rt.blockCbpBits[0], rt.blockCbpBits[1],
      rt.blockCbpBits[5], rt.blockCbpBits[6], rt.transformSkipBits[0], rt.transformSkipBits[1]
    };
    const Int q = std::clamp(qp, kAnchors[0], kAnchors[5]);
    Int       l = 0;
    while (l < 4 && q > kAnchors[l + 1])
    {
      ++l;
    }
    const Int span = kAnchors[l + 1] - kAnchors[l];
    const Int w    = q - kAnchors[l];
    const Int half = span >> 1;
    for (Int i = 0; i < 24; ++i)
    {
      const Int value = ((span - w) * expected[l][i] + w * expected[l + 1][i] + half) / span;
      TEST_CHECK(actual[i / 2][i % 2] == value);
    }

    Ctx ctx;
    ctx.init(I_SLICE, qp);
    for (uint16_t i = 0; i < rt.quantCbpBits.size(); ++i)
    {
      for (Int b : { 0, 1 })
      {
        TEST_CHECK(rt.quantCbpBits[i][b] == ctx[ContextSetCfg::QtCbf(i)].getEntropyBits(b));
        if (i != 0 && i != 1 && i != 5 && i != 6)
        {
          TEST_CHECK(rt.blockCbpBits[i][b] == rt.quantCbpBits[i][b]);
        }
      }
    }
  }
}

void testStaticRateEstimatorAndFixedPointSao()
{
  // 1. Compare StaticRateEstimator against CABACWriter initialized at I_SLICE across QPs
  for (Int qp : { 0, 22, 32, 37, 51 })
  {
    StaticRateTable rt;
    rt.initForIntraQp(qp);

    // Compare syntax traversal at equal prices. The fitted prices are tested separately.
    Ctx initial;
    initial.init(I_SLICE, qp);
    auto costs = [&](uint16_t id)
    {
      return std::array<int32_t, 2>{ initial[id].getEntropyBits(0), initial[id].getEntropyBits(1) };
    };
    for (uint16_t i = 0; i < rt.splitFlagBits.size(); ++i)
      rt.splitFlagBits[i] = costs(ContextSetCfg::SplitFlag(i));
    for (uint16_t i = 0; i < rt.transformSkipBits.size(); ++i)
      rt.transformSkipBits[i] = costs(ContextSetCfg::TransformSkip(i));
    rt.partSizeBits            = costs(ContextSetCfg::PartSize(0));
    rt.intraLumaPredModeBits   = costs(ContextSetCfg::IntraLumaPredMode(0));
    rt.intraChromaPredModeBits = costs(ContextSetCfg::IntraChromaPredMode(0));
    rt.blockCbpBits            = rt.quantCbpBits;

    Slice slice;
    slice.sliceType                        = I_SLICE;
    slice.sliceQp                          = qp;
    slice.encCABACTableIdx                 = I_SLICE;
    slice.sps.extendedPrecision            = false;
    slice.sps.cabacBypassAlignment         = false;
    slice.sps.persistentRiceAdaptation     = false;
    slice.sps.bitDepths.recon[0]           = 8;
    slice.sps.bitDepths.recon[1]           = 8;
    slice.sps.maxLog2TrDynamicRange[0]     = 15;
    slice.sps.maxLog2TrDynamicRange[1]     = 15;
    slice.pps.useTransformSkip             = true;
    slice.pps.log2MaxTransformSkipBlockSize = 2;
    slice.pps.signDataHidingEnabled        = true;

    auto makeFreshEst = [&](BitEstimator& est)
    {
      est.init(nullptr);
      est.getCtx().init(I_SLICE, qp);
      est.start();
      est.setBinCountingEnableFlag(true);
      est.resetBits();
    };

    // Split flag: exact Q15 match
    for (UInt ctx = 0; ctx < 3u; ++ctx)
    {
      for (bool split : { false, true })
      {
        BitEstimator est;
        makeFreshEst(est);
        CABACWriter(est).codeSplitFlag(split, ctx);
        const uint64_t refFrac = est.getEstFracBits();
        const uint32_t gotFrac = StaticRateEstimator::estimateSplitFlagFracBits(rt, split, ctx);
        TEST_CHECK(gotFrac == refFrac);
      }
    }

    // Luma modes 0..34: exact Q15 match
    const Int mpm[NUM_MOST_PROBABLE_MODES] = { 0, 1, 26 };
    for (UInt mode = 0; mode < 35u; ++mode)
    {
      BitEstimator est;
      makeFreshEst(est);
      const UInt bits = CABACWriter(est).estimateLumaModeBits(est, mode, mpm);
      const uint32_t gotFrac = StaticRateEstimator::estimateLumaModeFracBits(rt, mode, mpm);
      TEST_CHECK(gotFrac == est.getEstFracBits());
      TEST_CHECK((gotFrac >> 15) == bits);
    }

    // Chroma modes + zero-CBF subtree: exact Q15 match
    for (UInt chromaMode : { 0u, 1u, 10u, 26u, static_cast<UInt>(DM_CHROMA_IDX) })
    {
      BitEstimator est;
      makeFreshEst(est);
      CodingUnit cu;
      cu.lumaArea             = Area(0, 0, 8, 8);
      cu.numPUs               = 1u;
      cu.pus[0].lumaIntraMode = 5u;
      cu.chromaIntraMode      = static_cast<uint8_t>(chromaMode);
      RQTNode root;
      root.lumaArea            = cu.lumaArea;
      root.tb[COMPONENT_Y].present = true;
      root.tb[COMPONENT_Cb].present = true;
      root.tb[COMPONENT_Cr].present = true;
      cu.rqt.nodes.push_back(root);
      IntraCoeffSource cabacCoeffs;
      std::array<const TCoeff*, MAX_NUM_COMPONENT> compCoeffs{};
      CABACWriter(est).estimateIntraSubtreeBits(cu, slice, false, true, true, -1, mpm, cabacCoeffs);
      const Int      refBits = static_cast<Int>(est.getNumWrittenBits());
      const uint32_t gotFrac =
        StaticRateEstimator::estimateIntraSubtreeFracBits(rt, cu, slice, false, true, true, -1, mpm, compCoeffs);
      const Int      gotBits = static_cast<Int>((gotFrac + 16384u) >> 15);
      TEST_CHECK(std::abs(gotBits - refBits) <= 2);
      TEST_CHECK(StaticRateEstimator::estimateChromaModeFracBits(rt, chromaMode) < gotFrac);
    }

    // Transform blocks (normal & TS)
    {
      CodingUnit cu;
      cu.lumaArea             = Area(0, 0, 8, 8);
      cu.numPUs               = 1u;
      cu.pus[0].lumaArea      = Area(0, 0, 8, 8);
      cu.pus[0].lumaIntraMode = 1u;

      std::array<TCoeff, 16> blk = { 7, -3, 2, 0, -1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
      const CCoeffBuf        cBuf(blk.data(), 4, 4, 4);

      for (bool ts : { false, true })
      {
        BitEstimator est;
        makeFreshEst(est);
        CABACWriter(est).estimateIntraChromaBlockBits(cu, COMPONENT_Y, true, ts, cBuf, slice, 0u);
        const Int      refBits = static_cast<Int>(est.getNumWrittenBits());
        const uint32_t gotFrac = StaticRateEstimator::estimateIntraChromaBlockFracBits(rt, cu, COMPONENT_Y, true, ts, cBuf, slice);
        const Int      gotBits = static_cast<Int>((gotFrac + 16384u) >> 15);
        TEST_CHECK(gotFrac > 0u);
        TEST_CHECK(std::abs(gotBits - refBits) <= 4);
      }
    }

    // SAO block params
    {
      const Bool sliceEnabled[MAX_NUM_COMPONENT] = { 1, 1, 1 };
      SAOBlkParam blkOff;
      blkOff.reset();
      blkOff[COMPONENT_Y].modeIdc  = SAO_MODE_OFF;
      blkOff[COMPONENT_Cb].modeIdc = SAO_MODE_OFF;
      blkOff[COMPONENT_Cr].modeIdc = SAO_MODE_OFF;

      SAOBlkParam blkEo = blkOff;
      blkEo[COMPONENT_Y].modeIdc   = SAO_MODE_NEW;
      blkEo[COMPONENT_Y].typeIdc   = SAO_TYPE_EO_0;
      blkEo[COMPONENT_Y].offset[0] = 2;
      blkEo[COMPONENT_Y].offset[1] = 1;
      blkEo[COMPONENT_Y].offset[3] = -1;
      blkEo[COMPONENT_Y].offset[4] = -2;

      SAOBlkParam blkBo = blkOff;
      blkBo[COMPONENT_Y].modeIdc     = SAO_MODE_NEW;
      blkBo[COMPONENT_Y].typeIdc     = SAO_TYPE_BO;
      blkBo[COMPONENT_Y].typeAuxInfo = 12;
      blkBo[COMPONENT_Y].offset[12]  = 3;
      blkBo[COMPONENT_Y].offset[13]  = -2;

      SAOBlkParam blkMergeLeft = blkOff;
      blkMergeLeft[COMPONENT_Y].modeIdc = SAO_MODE_MERGE;
      blkMergeLeft[COMPONENT_Y].typeIdc = SAO_MERGE_LEFT;

      SAOBlkParam blkMergeAbove = blkOff;
      blkMergeAbove[COMPONENT_Y].modeIdc = SAO_MODE_MERGE;
      blkMergeAbove[COMPONENT_Y].typeIdc = SAO_MERGE_ABOVE;

      for (const auto& param : { blkOff, blkEo, blkBo, blkMergeLeft, blkMergeAbove })
      {
        for (bool onlyMerge : { true, false })
        {
          BitEstimator est;
          makeFreshEst(est);
          SAOBlkParam copyParam = param;
          CABACWriter(est).codeSAOBlkParam(copyParam, slice.sps.bitDepths, sliceEnabled, true, true, onlyMerge);
          const Int      refBits = static_cast<Int>(est.getNumWrittenBits());
          const uint32_t gotFrac =
            StaticRateEstimator::estimateSaoBlkParamFracBits(rt, param, slice.sps.bitDepths, sliceEnabled, true, true, onlyMerge);
          const Int gotBits = static_cast<Int>((gotFrac + 16384u) >> 15);
          if (onlyMerge)
          {
            if (param[COMPONENT_Y].modeIdc == SAO_MODE_MERGE && param[COMPONENT_Y].typeIdc == SAO_MERGE_LEFT)
            {
              TEST_CHECK(gotFrac == est.getEstFracBits());
            }
            else
            {
              TEST_CHECK(std::abs(gotBits - refBits) <= 2);
            }
          }
          else
          {
            TEST_CHECK(gotFrac > 0u);
            TEST_CHECK(std::abs(gotBits - refBits) <= 2);
          }
        }
      }
    }
  }

  // 2. End-to-end Fast mode with SAO enabled (both saoLcuBoundary = true and false) at QP=0,22,32,51
  for (bool saoBoundary : { true, false })
  {
    for (Int qp : { 0, 22, 32, 51 })
    {
      EncCfg cfg;
      cfg.mode                    = EncMode::Fast;
      cfg.sourceWidth             = 128;
      cfg.sourceHeight            = 128;
      cfg.framesToBeEncoded       = 1;
      cfg.qp                      = qp;
      cfg.useSAO                  = true;
      cfg.saoLcuBoundary          = saoBoundary;
      cfg.maxPartitionDepth       = 4;
      cfg.quadtreeTULog2MaxSize   = 5;
      cfg.quadtreeTUMaxDepthIntra = 1;

      std::vector<Pel> yBuf(128u * 128u);
      std::vector<Pel> uBuf(64u * 64u, 112);
      std::vector<Pel> vBuf(64u * 64u, 144);
      for (UInt y = 0; y < 128u; ++y)
      {
        for (UInt x = 0; x < 128u; ++x)
        {
          const Int base     = (((x / 16u) + (y / 16u)) & 1u) ? 210 : 40;
          yBuf[y * 128u + x] = static_cast<Pel>((base + ((x * 7u + y * 13u) & 31u)) & 0xFF);
        }
      }
      const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
        CPelBuf(yBuf.data(), 128, 128u, 128u),
        CPelBuf(uBuf.data(), 64, 64u, 64u),
        CPelBuf(vBuf.data(), 64, 64u, 64u),
      };

      auto encodeOnce = [&]()
      {
        EncLib      enc;
        std::string errMsg;
        TEST_CHECK(enc.init(cfg, &errMsg));
        std::vector<NalUnitPacket> au;
        Picture                    rec;
        EncFrameStats              stats;
        enc.encodePicture(0, org, au, rec, &stats);
        TEST_CHECK(!au.empty());
        TEST_CHECK(stats.bits > 0u);
        std::vector<uint8_t> flat;
        for (const auto& nalu : au)
        {
          flat.insert(flat.end(), nalu.nalUnitData.begin(), nalu.nalUnitData.end());
        }
        enc.destroy();
        return flat;
      };

      const auto bsA = encodeOnce();
      const auto bsB = encodeOnce();
      TEST_CHECK(bsA == bsB);
    }
  }
}

void testTilesWppAndMultiSlice()
{
  // 1. Verify Picture::create uniform and non-uniform 2x2 tile TS/RS/tileIdx maps on 576x192 (9x3 CTUs)
  {
    SequenceParams sps;
    sps.picWidth    = 576;
    sps.picHeight   = 192;
    sps.ctuWidth    = 64;
    sps.ctuHeight   = 64;
    sps.chromaFormat = CHROMA_420;

    PictureParams pps;
    pps.numTileColumnsMinus1 = 1;
    pps.numTileRowsMinus1    = 1;
    pps.tileUniformSpacing   = false;
    pps.tileColumnWidths     = { 4u }; // col0=4 CTUs (256px), col1=5 CTUs (320px)
    pps.tileRowHeights       = { 1u }; // row0=1 CTU, row1=2 CTUs

    Picture pic;
    pic.create(sps, pps);
    TEST_CHECK(pic.widthInCtus == 9u && pic.heightInCtus == 3u && pic.numCtus == 27u);
    TEST_CHECK(pic.tiles.size() == 4u);
    TEST_CHECK(pic.tiles[0].firstCtuRsAddr == 0u && pic.tiles[0].widthInCtus == 4u && pic.tiles[0].heightInCtus == 1u);
    TEST_CHECK(pic.tiles[1].firstCtuRsAddr == 4u && pic.tiles[1].widthInCtus == 5u && pic.tiles[1].heightInCtus == 1u);
    TEST_CHECK(pic.tiles[2].firstCtuRsAddr == 9u && pic.tiles[2].widthInCtus == 4u && pic.tiles[2].heightInCtus == 2u);
    TEST_CHECK(pic.tiles[3].firstCtuRsAddr == 13u && pic.tiles[3].widthInCtus == 5u && pic.tiles[3].heightInCtus == 2u);
    // TS 0..3 -> Tile 0, TS 4..8 -> Tile 1
    TEST_CHECK(pic.ctuTsToRsAddrMap[3] == 3u && pic.ctuTsToRsAddrMap[4] == 4u);
    TEST_CHECK(pic.tileIdxMap[4] == 1u && pic.tileIdxMap[9] == 2u && pic.tileIdxMap[13] == 3u);
    TEST_CHECK(pic.ctuRsToTsAddrMap[10] == 10u);
    TEST_CHECK(pic.ctuTsToRsAddrMap[9] == 9u && pic.ctuTsToRsAddrMap[13] == 18u);
    pic.destroy();
  }

  // 2. End-to-end determinism & boundary safety for Exact and Fast across Tiles, WPP, and Multi-Slice
  auto runEncCase = [](EncMode mode, Int w, Int h, Int qp,
                       bool uniformTiles, Int tileColsM1, Int tileRowsM1, bool lfCrossTile,
                       bool wpp, Int sliceMode, Int sliceArg, bool lfCrossSlice)
  {
    EncCfg cfg;
    cfg.mode                    = mode;
    cfg.sourceWidth             = w;
    cfg.sourceHeight            = h;
    cfg.framesToBeEncoded       = 1;
    cfg.qp                      = qp;
    cfg.useSAO                  = true;
    cfg.tileUniformSpacing      = uniformTiles;
    cfg.numTileColumnsMinus1    = tileColsM1;
    cfg.numTileRowsMinus1       = tileRowsM1;
    cfg.lfCrossTileBoundaryFlag = lfCrossTile;
    cfg.waveFrontSynchro        = wpp;
    cfg.sliceMode               = sliceMode;
    cfg.sliceArgument           = sliceArg;
    cfg.lfCrossSliceBoundaryFlag = lfCrossSlice;
    cfg.quadtreeTUMaxDepthIntra = (mode == EncMode::Fast) ? 1u : 3u;

    const UInt       cw = static_cast<UInt>(w) / 2u;
    const UInt       ch = static_cast<UInt>(h) / 2u;
    std::vector<Pel> yBuf(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<Pel> uBuf(cw * ch);
    std::vector<Pel> vBuf(cw * ch);
    for (Int y = 0; y < h; ++y)
    {
      for (Int x = 0; x < w; ++x)
      {
        const Int blk = (((x / 16) + (y / 16)) & 1) ? 224 : 28;
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<Pel>((blk + ((x * 5 + y * 9) & 31)) & 0xFF);
      }
    }
    for (UInt i = 0; i < cw * ch; ++i)
    {
      uBuf[i] = static_cast<Pel>((96 + (i % 64)) & 0xFF);
      vBuf[i] = static_cast<Pel>((160 - (i % 64)) & 0xFF);
    }

    const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };

    auto runOnce = [&]() -> std::vector<uint8_t>
    {
      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      std::vector<NalUnitPacket> au;
      Picture                    rec;
      EncFrameStats              stats;
      enc.encodePicture(0, org, au, rec, &stats);
      TEST_CHECK(!au.empty());
      TEST_CHECK(stats.bits > 0u);
      TEST_CHECK(!rec.ctuTsToRsAddrMap.empty());
      TEST_CHECK(!rec.tileIdxMap.empty());
      TEST_CHECK(rec.ctuSliceIdx.size() == rec.numCtus);
      for (const Slice& s : rec.slices)
      {
        for (UInt ts = s.sliceCurStartCtuTsAddr; ts < s.sliceCurEndCtuTsAddr; ++ts)
        {
          const UInt rs = rec.ctuTsToRsAddrMap[ts];
          TEST_CHECK(rec.sliceForCtu(rs).sliceIdx == s.sliceIdx);
          const UInt sub = rec.substreamForCtuAddr(ts, false, rec.sliceForCtu(rs));
          if (wpp)
          {
            TEST_CHECK(sub == ts / rec.widthInCtus);
          }
          else if (tileColsM1 > 0 || tileRowsM1 > 0)
          {
            TEST_CHECK(sub == rec.tileIdxMap[rs]);
          }
          else
          {
            TEST_CHECK(sub == 0u);
          }
        }
      }
      std::vector<uint8_t> flat;
      for (const auto& pkt : au)
      {
        flat.insert(flat.end(), pkt.nalUnitData.begin(), pkt.nalUnitData.end());
      }
      enc.destroy();
      return flat;
    };

    const auto bsA = runOnce();
    const auto bsB = runOnce();
    TEST_CHECK(bsA == bsB);
  };

  for (EncMode m : { EncMode::Exact, EncMode::Fast })
  {
    runEncCase(m, 512, 256, 32, true, 1, 1, false, false, 0, 0, true);
    runEncCase(m, 512, 256, 0,  true, 1, 1, true,  false, 3, 1, false);
    runEncCase(m, 512, 256, 32, true, 1, 1, true,  false, 3, std::numeric_limits<Int>::max(), true);
    runEncCase(m, 256, 256, 32, false, 0, 0, true, true,  0, 0, true);
    runEncCase(m, 256, 256, 51, false, 0, 0, true, false, 1, 5, false);
  }

  // 3. Reject boundary overflow & out-of-range Tile/Slice configs
  {
    auto expectInitReject = [](const EncCfg& badCfg)
    {
      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(!enc.init(badCfg, &errMsg));
      TEST_CHECK(!errMsg.empty());
    };

    EncCfg wrapCols;
    wrapCols.sourceWidth           = 512;
    wrapCols.sourceHeight          = 256;
    wrapCols.framesToBeEncoded     = 1;
    wrapCols.tileUniformSpacing    = false;
    wrapCols.numTileColumnsMinus1  = 3;
    wrapCols.tileColumnWidthArray  = { 2147483647u, 2147483647u, 4u };
    expectInitReject(wrapCols);

    EncCfg wrapRows;
    wrapRows.sourceWidth          = 512;
    wrapRows.sourceHeight         = 256;
    wrapRows.framesToBeEncoded    = 1;
    wrapRows.tileUniformSpacing   = false;
    wrapRows.numTileRowsMinus1    = 3;
    wrapRows.tileRowHeightArray   = { 2147483647u, 2147483647u, 4u };
    expectInitReject(wrapRows);

    for (bool uniform : { true, false })
    {
      EncCfg maxCols;
      maxCols.sourceWidth          = 512;
      maxCols.sourceHeight         = 256;
      maxCols.framesToBeEncoded    = 1;
      maxCols.tileUniformSpacing   = uniform;
      maxCols.numTileColumnsMinus1 = std::numeric_limits<Int>::max();
      expectInitReject(maxCols);

      EncCfg maxRows;
      maxRows.sourceWidth        = 512;
      maxRows.sourceHeight       = 256;
      maxRows.framesToBeEncoded  = 1;
      maxRows.tileUniformSpacing = uniform;
      maxRows.numTileRowsMinus1  = std::numeric_limits<Int>::max();
      expectInitReject(maxRows);
    }
  }

  // 4. Reusing the same output Picture across different Tile layouts (same tiles.size())
  {
    auto checkReusedPicLayout = [](EncMode mode)
    {
      auto runLayout = [](EncMode m, Int w, Int h, bool uniform, Int colsM1, Int rowsM1,
                          const std::vector<UInt>& colWidths, Picture& sharedRec)
      {
        EncCfg cfg;
        cfg.mode                    = m;
        cfg.sourceWidth             = w;
        cfg.sourceHeight            = h;
        cfg.framesToBeEncoded       = 1;
        cfg.qp                      = 32;
        cfg.tileUniformSpacing      = uniform;
        cfg.numTileColumnsMinus1    = colsM1;
        cfg.numTileRowsMinus1       = rowsM1;
        cfg.tileColumnWidthArray    = colWidths;
        cfg.quadtreeTUMaxDepthIntra = (m == EncMode::Fast) ? 1u : 3u;

        const UInt       cw = static_cast<UInt>(w) / 2u;
        const UInt       ch = static_cast<UInt>(h) / 2u;
        std::vector<Pel> yBuf(static_cast<size_t>(w) * static_cast<size_t>(h), Pel(120));
        std::vector<Pel> uBuf(cw * ch, Pel(128));
        std::vector<Pel> vBuf(cw * ch, Pel(128));
        const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
          CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
          CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
          CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
        };

        EncLib      enc;
        std::string errMsg;
        TEST_CHECK(enc.init(cfg, &errMsg));
        std::vector<NalUnitPacket> au;
        EncFrameStats              stats;
        enc.encodePicture(0, org, au, sharedRec, &stats);
        TEST_CHECK(!au.empty());
        TEST_CHECK(stats.bits > 0u);
        for (UInt ts = 0u; ts < sharedRec.numCtus; ++ts)
        {
          const UInt rs = sharedRec.ctuTsToRsAddrMap[ts];
          TEST_CHECK(sharedRec.substreamForCtuAddr(ts, false, sharedRec.sliceForCtu(rs)) == sharedRec.tileIdxMap[rs]);
        }
        enc.destroy();
      };

      // Case A: 2x1 -> 1x2 uniform tiles (both have tiles.size() == 2)
      Picture recUniform;
      runLayout(mode, 512, 256, true, 1, 0, {}, recUniform);
      TEST_CHECK(recUniform.tiles.size() == 2u);
      TEST_CHECK(recUniform.tiles[0].widthInCtus == 4u && recUniform.tiles[0].heightInCtus == 4u);
      runLayout(mode, 512, 256, true, 0, 1, {}, recUniform);
      TEST_CHECK(recUniform.tiles.size() == 2u);
      TEST_CHECK(recUniform.tiles[0].widthInCtus == 8u && recUniform.tiles[0].heightInCtus == 2u);
      TEST_CHECK(recUniform.tiles[1].firstCtuRsAddr == 16u);
      TEST_CHECK(recUniform.tileIdxMap[8] == 0u && recUniform.tileIdxMap[16] == 1u);

      // Case B: non-uniform 2x1 {4,5} -> {5,4} tiles on 576x192 (both 2x1, different widths)
      Picture recNonUniform;
      runLayout(mode, 576, 192, false, 1, 0, { 4u }, recNonUniform);
      TEST_CHECK(recNonUniform.tiles.size() == 2u && recNonUniform.tiles[0].widthInCtus == 4u);
      runLayout(mode, 576, 192, false, 1, 0, { 5u }, recNonUniform);
      TEST_CHECK(recNonUniform.tiles.size() == 2u);
      TEST_CHECK(recNonUniform.tiles[0].widthInCtus == 5u && recNonUniform.tiles[1].widthInCtus == 4u);
      TEST_CHECK(recNonUniform.tiles[1].firstCtuRsAddr == 5u);
      TEST_CHECK(recNonUniform.tileIdxMap[4] == 0u && recNonUniform.tileIdxMap[5] == 1u);
    };

    checkReusedPicLayout(EncMode::Exact);
    checkReusedPicLayout(EncMode::Fast);
  }
}

void testFastModeNxNRqtFrameReuseAndEmptyInput()
{
  const Int    w  = 64;
  const Int    h  = 64;
  const UInt   cw = 32u;
  const UInt   ch = 32u;

  auto makeFrame = [&](Int seed)
  {
    std::array<std::vector<Pel>, MAX_NUM_COMPONENT> planes;
    planes[COMPONENT_Y].resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    planes[COMPONENT_Cb].resize(cw * ch);
    planes[COMPONENT_Cr].resize(cw * ch);
    for (Int y = 0; y < h; ++y)
    {
      for (Int x = 0; x < w; ++x)
      {
        const Int chk = (((x / 8) ^ (y / 8)) & 1) ? 240 : 16;
        planes[COMPONENT_Y][static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<Pel>((chk + ((x * 7 + y * 11 + seed * 29) & 15)) & 0xFF);
      }
    }
    for (UInt i = 0; i < cw * ch; ++i)
    {
      planes[COMPONENT_Cb][i] = static_cast<Pel>((64 + ((i + static_cast<UInt>(seed) * 19u) & 127u)) & 0xFF);
      planes[COMPONENT_Cr][i] = static_cast<Pel>((192 - ((i + static_cast<UInt>(seed) * 23u) & 127u)) & 0xFF);
    }
    return planes;
  };

  auto viewsOf = [&](const std::array<std::vector<Pel>, MAX_NUM_COMPONENT>& planes)
  {
    return std::array<CPelBuf, MAX_NUM_COMPONENT>{
      CPelBuf(planes[COMPONENT_Y].data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(planes[COMPONENT_Cb].data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(planes[COMPONENT_Cr].data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };
  };

  // 1. Sweep MaxPartitionDepth (1..4) x QuadtreeTULog2MaxSize (2..5) on Fast mode (covers all 6 multi-level SIZE_NxN configs)
  const auto chkPlanes = makeFrame(0);
  const auto chkOrg    = viewsOf(chkPlanes);
  for (UInt depth = 1u; depth <= 4u; ++depth)
  {
    for (UInt tuMax = 2u; tuMax <= 5u; ++tuMax)
    {
      EncCfg cfg;
      cfg.mode                    = EncMode::Fast;
      cfg.sourceWidth             = w;
      cfg.sourceHeight            = h;
      cfg.framesToBeEncoded       = 1;
      cfg.qp                      = 22;
      cfg.useSAO                  = true;
      cfg.maxPartitionDepth       = depth;
      cfg.quadtreeTULog2MinSize   = 2u;
      cfg.quadtreeTULog2MaxSize   = tuMax;
      cfg.quadtreeTUMaxDepthIntra = 3u;

      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      std::vector<NalUnitPacket> au;
      Picture                    rec;
      EncFrameStats              stats;
      enc.encodePicture(0, chkOrg, au, rec, &stats);
      TEST_CHECK(!au.empty());
      TEST_CHECK(stats.bits > 0u);
      TEST_CHECK(rec.picWidth == w && rec.picHeight == h);
      enc.destroy();
    }
  }

  // 2. Multi-frame resetForNewFrame(): 3 frames encoded sequentially must match encoding each frame independently
  const std::array<std::array<std::vector<Pel>, MAX_NUM_COMPONENT>, 3> seqFrames = {
    makeFrame(1), makeFrame(2), makeFrame(3)
  };
  for (EncMode m : { EncMode::Exact, EncMode::Fast })
  {
    EncCfg cfg;
    cfg.mode                    = m;
    cfg.sourceWidth             = w;
    cfg.sourceHeight            = h;
    cfg.framesToBeEncoded       = 3;
    cfg.qp                      = 27;
    cfg.useSAO                  = true;
    cfg.quadtreeTUMaxDepthIntra = (m == EncMode::Fast) ? 1u : 3u;

    EncLib      seqEnc;
    std::string errMsg;
    TEST_CHECK(seqEnc.init(cfg, &errMsg));
    Picture seqRec;
    for (Int poc = 0; poc < 3; ++poc)
    {
      std::vector<NalUnitPacket> seqAu;
      EncFrameStats              seqStats;
      seqEnc.encodePicture(poc, viewsOf(seqFrames[static_cast<size_t>(poc)]), seqAu, seqRec, &seqStats);

      EncCfg soloCfg              = cfg;
      soloCfg.framesToBeEncoded   = 1;
      EncLib soloEnc;
      TEST_CHECK(soloEnc.init(soloCfg, &errMsg));
      std::vector<NalUnitPacket> soloAu;
      Picture                    soloRec;
      EncFrameStats              soloStats;
      soloEnc.encodePicture(poc, viewsOf(seqFrames[static_cast<size_t>(poc)]), soloAu, soloRec, &soloStats);
      TEST_CHECK(seqAu.size() == soloAu.size());
      for (size_t i = 0; i < seqAu.size(); ++i)
      {
        TEST_CHECK(seqAu[i].nalUnitData == soloAu[i].nalUnitData);
      }
      TEST_CHECK(seqStats.bits == soloStats.bits);
      for (ComponentID comp : { COMPONENT_Y, COMPONENT_Cb, COMPONENT_Cr })
      {
        const CPelBuf a = seqRec.recBuf(comp);
        const CPelBuf b = soloRec.recBuf(comp);
        TEST_CHECK(a.width == b.width && a.height == b.height);
        for (UInt y = 0; y < a.height; ++y)
        {
          TEST_CHECK(std::memcmp(a.row(y), b.row(y), static_cast<size_t>(a.width) * sizeof(Pel)) == 0);
        }
      }
      soloEnc.destroy();
    }
    seqEnc.destroy();
  }

  // 3. Empty CPelBuf input must be handled without out-of-bounds access
  {
    EncCfg cfg;
    cfg.mode              = EncMode::Fast;
    cfg.sourceWidth       = 64;
    cfg.sourceHeight      = 64;
    cfg.framesToBeEncoded = 1;
    cfg.qp                = 32;

    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(cfg, &errMsg));
    const std::array<CPelBuf, MAX_NUM_COMPONENT> emptyOrg{};
    std::vector<NalUnitPacket>                   au;
    Picture                                      rec;
    EncFrameStats                                stats;
    enc.encodePicture(0, emptyOrg, au, rec, &stats);
    TEST_CHECK(!au.empty());
    TEST_CHECK(stats.bits > 0u);
    enc.destroy();
  }
}

void testSaoOffsetSubBlockEquivalence()
{
  constexpr UInt ctuW = 16u;
  constexpr UInt ctuH = 16u;
  constexpr UInt pad  = 1u;
  constexpr UInt winW = ctuW + 2u * pad;
  constexpr UInt winH = ctuH + 2u * pad;

  std::vector<Pel> srcBuf(winW * winH);
  for (UInt y = 0; y < winH; ++y)
  {
    for (UInt x = 0; x < winW; ++x)
    {
      srcBuf[y * winW + x] = static_cast<Pel>((x * 19u + y * 29u + ((x ^ y) * 7u)) & 0xFFu);
    }
  }

  CPelBuf srcWin(srcBuf.data(), static_cast<ptrdiff_t>(winW), winW, winH);
  CPelBuf srcCtu(srcBuf.data() + pad * winW + pad, static_cast<ptrdiff_t>(winW), ctuW, ctuH);

  SampleAdaptiveOffset sao;
  sao.create(static_cast<Int>(ctuW), static_cast<Int>(ctuH), CHROMA_420, ctuW, ctuH, 0u, 0u);

  const std::array<Int, 32> offsets = {
    -3, -1, 0, 2, 4,  -2, 1, -4, 3, 0, -1, 2, -3, 1, 4, -2,
    2,  -1, 3, 0, -4, 1,  2, -3, 0, 4, -2, 1, -1, 3, 0, -2
  };
  const std::array<Int, 5> saoTypes = {
    SAO_TYPE_EO_0, SAO_TYPE_EO_90, SAO_TYPE_EO_135, SAO_TYPE_EO_45, SAO_TYPE_BO
  };

  std::vector<Pel> refBuf(ctuW * ctuH, Pel(0));
  std::vector<Pel> fullSubBuf(ctuW * ctuH, Pel(0));
  std::vector<Pel> splitSubBuf(ctuW * ctuH, Pel(0));
  PelBuf           refPel(refBuf.data(), static_cast<ptrdiff_t>(ctuW), ctuW, ctuH);
  PelBuf           fullSubPel(fullSubBuf.data(), static_cast<ptrdiff_t>(ctuW), ctuW, ctuH);
  PelBuf           splitSubPel(splitSubBuf.data(), static_cast<ptrdiff_t>(ctuW), ctuW, ctuH);

  const Area ctuArea(0, 0, ctuW, ctuH);
  const Position winOrig(-static_cast<Int>(pad), -static_cast<Int>(pad));

  for (UInt mask = 0u; mask < 256u; ++mask)
  {
    SaoBoundaryAvail avail;
    avail.left       = (mask & 0x01u) != 0u;
    avail.right      = (mask & 0x02u) != 0u;
    avail.above      = (mask & 0x04u) != 0u;
    avail.below      = (mask & 0x08u) != 0u;
    avail.aboveLeft  = (mask & 0x10u) != 0u;
    avail.aboveRight = (mask & 0x20u) != 0u;
    avail.belowLeft  = (mask & 0x40u) != 0u;
    avail.belowRight = (mask & 0x80u) != 0u;

    for (Int typeIdx : saoTypes)
    {
      for (UInt y = 0; y < ctuH; ++y)
      {
        std::memcpy(refBuf.data() + static_cast<size_t>(y) * ctuW, srcCtu.row(y), ctuW * sizeof(Pel));
      }
      std::fill(fullSubBuf.begin(), fullSubBuf.end(), Pel(0));
      std::fill(splitSubBuf.begin(), splitSubBuf.end(), Pel(0));

      sao.offsetBlock(8, typeIdx, offsets.data(), srcCtu, refPel, avail);
      SampleAdaptiveOffset::offsetSubBlock(8, typeIdx, offsets.data(), srcWin, winOrig, fullSubPel, ctuArea, ctuArea, avail);
      TEST_CHECK(refBuf == fullSubBuf);

      const Area q0(0, 0, 11, 11);
      const Area q1(11, 0, 5, 11);
      const Area q2(0, 11, 11, 5);
      const Area q3(11, 11, 5, 5);
      SampleAdaptiveOffset::offsetSubBlock(8, typeIdx, offsets.data(), srcWin, winOrig, splitSubPel, ctuArea, q0, avail);
      SampleAdaptiveOffset::offsetSubBlock(8, typeIdx, offsets.data(), srcWin, winOrig, splitSubPel, ctuArea, q1, avail);
      SampleAdaptiveOffset::offsetSubBlock(8, typeIdx, offsets.data(), srcWin, winOrig, splitSubPel, ctuArea, q2, avail);
      SampleAdaptiveOffset::offsetSubBlock(8, typeIdx, offsets.data(), srcWin, winOrig, splitSubPel, ctuArea, q3, avail);
      TEST_CHECK(refBuf == splitSubBuf);
    }
  }
  sao.destroy();
}

void testCtuStreamingAllConfigs()
{
  struct StreamCase
  {
    Int  w;
    Int  h;
    Int  frames;
    Int  qp;
    bool useSao;
    bool saoLcuBoundary;
    bool loopFilterDisable;
    bool uniformTiles;
    Int  tileColsM1;
    Int  tileRowsM1;
    bool lfCrossTile;
    bool wpp;
    Int  sliceMode;
    Int  sliceArg;
    bool lfCrossSlice;
    bool confWin;
    Int  tuDepth;
    Int  tuLog2Max;
  };

  const std::vector<StreamCase> cases = {
    { 128, 128, 1, 32, false, false, false, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
    { 128, 128, 1, 27, true, true, false, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
    { 128, 128, 1, 32, false, false, true, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
    { 64, 64, 1, 0, true, false, false, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
    { 64, 64, 1, 51, true, false, false, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
    { 66, 66, 1, 32, true, true, false, true, 0, 0, true, false, 0, 0, true, true, 1, 5 },
    { 8, 8, 1, 32, true, false, false, true, 0, 0, true, false, 0, 0, true, true, 1, 3 },
    { 512, 256, 1, 32, true, false, false, true, 1, 0, false, false, 0, 0, true, false, 1, 5 },
    { 512, 256, 1, 32, true, true, false, true, 1, 1, true, false, 0, 0, true, false, 1, 5 },
    { 512, 256, 1, 32, true, false, false, true, 1, 1, false, false, 0, 0, true, false, 1, 5 },
    { 576, 192, 1, 32, true, false, false, false, 1, 1, true, false, 0, 0, true, false, 1, 5 },
    { 256, 256, 1, 32, true, false, false, true, 0, 0, true, true, 0, 0, true, false, 1, 5 },
    { 256, 256, 1, 32, true, true, false, true, 0, 0, true, false, 1, 5, false, false, 1, 5 },
    { 256, 256, 1, 32, true, false, false, true, 0, 0, true, false, 1, 3, true, false, 1, 5 },
    { 512, 256, 1, 32, true, false, false, true, 1, 1, true, false, 3, 1, false, false, 1, 5 },
    { 128, 128, 3, 32, true, true, false, true, 0, 0, true, false, 0, 0, true, false, 1, 5 },
  };

  for (const StreamCase& tc : cases)
  {
    EncCfg cfg;
    cfg.mode                      = EncMode::Fast;
    const Int minCu               = static_cast<Int>(cfg.maxCUWidth >> (cfg.maxPartitionDepth - 1u));
    const Int encW                = tc.confWin ? (((tc.w + minCu - 1) / minCu) * minCu) : tc.w;
    const Int encH                = tc.confWin ? (((tc.h + minCu - 1) / minCu) * minCu) : tc.h;
    cfg.sourceWidth               = encW;
    cfg.sourceHeight              = encH;
    cfg.confWinRight              = encW - tc.w;
    cfg.confWinBottom             = encH - tc.h;
    cfg.framesToBeEncoded         = tc.frames;
    cfg.qp                        = tc.qp;
    cfg.useSAO                    = tc.useSao;
    cfg.saoLcuBoundary            = tc.saoLcuBoundary;
    cfg.loopFilterDisable         = tc.loopFilterDisable;
    cfg.tileUniformSpacing        = tc.uniformTiles;
    cfg.numTileColumnsMinus1      = tc.tileColsM1;
    cfg.numTileRowsMinus1         = tc.tileRowsM1;
    if (!tc.uniformTiles)
    {
      cfg.tileColumnWidthArray = { 4 };
      cfg.tileRowHeightArray   = { 1 };
    }
    cfg.lfCrossTileBoundaryFlag   = tc.lfCrossTile;
    cfg.waveFrontSynchro          = tc.wpp;
    cfg.sliceMode                 = tc.sliceMode;
    cfg.sliceArgument             = tc.sliceArg;
    cfg.lfCrossSliceBoundaryFlag  = tc.lfCrossSlice;
    cfg.quadtreeTUMaxDepthIntra   = static_cast<UInt>(tc.tuDepth);
    cfg.quadtreeTULog2MaxSize     = static_cast<UInt>(tc.tuLog2Max);

    const UInt       cw = static_cast<UInt>(tc.w) / 2u;
    const UInt       ch = static_cast<UInt>(tc.h) / 2u;
    std::vector<Pel> yBuf(static_cast<size_t>(tc.w) * static_cast<size_t>(tc.h));
    std::vector<Pel> uBuf(cw * ch);
    std::vector<Pel> vBuf(cw * ch);

    auto runOnce = [&]()
    {
      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      std::vector<uint8_t> flatBs;
      Picture              rec;
      for (Int poc = 0; poc < tc.frames; ++poc)
      {
        for (Int y = 0; y < tc.h; ++y)
        {
          for (Int x = 0; x < tc.w; ++x)
          {
            const Int base = (((x / 8) ^ (y / 8)) & 1) ? 216 : 36;
            yBuf[static_cast<size_t>(y) * static_cast<size_t>(tc.w) + static_cast<size_t>(x)] =
              static_cast<Pel>((base + poc * 17 + ((x * 5 + y * 3) & 31)) & 0xFF);
          }
        }
        for (UInt y = 0; y < ch; ++y)
        {
          for (UInt x = 0; x < cw; ++x)
          {
            uBuf[y * cw + x] = static_cast<Pel>((96 + poc * 13 + x * 3 + y * 2) & 0xFF);
            vBuf[y * cw + x] = static_cast<Pel>((160 - poc * 11 + x * 2 + y * 5) & 0xFF);
          }
        }
        const std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
          CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(tc.w), static_cast<UInt>(tc.w), static_cast<UInt>(tc.h)),
          CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
          CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
        };
        std::vector<NalUnitPacket> au;
        EncFrameStats              stats;
        enc.encodePicture(poc, org, au, rec, &stats);
        TEST_CHECK(!au.empty());
        TEST_CHECK(stats.bits > 0u);
        TEST_CHECK(rec.orgPlanes[COMPONENT_Y].data.empty());
        TEST_CHECK(rec.recBuf(COMPONENT_Y).width == static_cast<UInt>(rec.picWidth));
        TEST_CHECK(rec.recBuf(COMPONENT_Y).height == static_cast<UInt>(rec.picHeight));
        TEST_CHECK(!rec.ctuTsToRsAddrMap.empty());
        TEST_CHECK(!rec.tileIdxMap.empty());
        TEST_CHECK(rec.ctuSliceIdx.size() == rec.numCtus);
        for (const Slice& s : rec.slices)
        {
          for (UInt ts = s.sliceCurStartCtuTsAddr; ts < s.sliceCurEndCtuTsAddr; ++ts)
          {
            const UInt rs = rec.ctuTsToRsAddrMap[ts];
            TEST_CHECK(rec.sliceForCtu(rs).sliceIdx == s.sliceIdx);
            const UInt sub = rec.substreamForCtuAddr(ts, false, rec.sliceForCtu(rs));
            if (tc.wpp)
            {
              TEST_CHECK(sub == ts / rec.widthInCtus);
            }
            else if (tc.tileColsM1 > 0 || tc.tileRowsM1 > 0)
            {
              TEST_CHECK(sub == rec.tileIdxMap[rs]);
            }
            else
            {
              TEST_CHECK(sub == 0u);
            }
          }
        }
        if (tc.sliceMode == 0)
        {
          if (tc.wpp)
          {
            const UInt hCtus = static_cast<UInt>((tc.h + 63) / 64);
            TEST_CHECK(rec.slice(0).substreamSizes.size() == (hCtus - 1u));
          }
          else if (tc.tileColsM1 > 0 || tc.tileRowsM1 > 0)
          {
            const UInt nTiles = static_cast<UInt>(tc.tileColsM1 + 1) * static_cast<UInt>(tc.tileRowsM1 + 1);
            TEST_CHECK(rec.slice(0).substreamSizes.size() == (nTiles - 1u));
          }
        }
        for (const auto& pkt : au)
        {
          flatBs.insert(flatBs.end(), pkt.nalUnitData.begin(), pkt.nalUnitData.end());
        }
      }
      enc.destroy();
      return flatBs;
    };

    TEST_CHECK(runOnce() == runOnce());
  }

  // Multi-CTU SAOLcuBoundary=1 + padded stride orgFrame vs tight stride orgFrame
  {
    constexpr Int  w       = 128;
    constexpr Int  h       = 128;
    constexpr UInt cw      = 64u;
    constexpr UInt ch      = 64u;
    constexpr UInt strideY = static_cast<UInt>(w) + 32u;
    constexpr UInt strideC = cw + 16u;

    EncCfg cfg;
    cfg.mode                    = EncMode::Fast;
    cfg.sourceWidth             = w;
    cfg.sourceHeight            = h;
    cfg.framesToBeEncoded       = 1;
    cfg.qp                      = 27;
    cfg.useSAO                  = true;
    cfg.saoLcuBoundary          = true;
    cfg.quadtreeTUMaxDepthIntra = 1;

    std::vector<Pel> tightY(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<Pel> tightU(cw * ch);
    std::vector<Pel> tightV(cw * ch);
    std::vector<Pel> padY(strideY * static_cast<size_t>(h), Pel(0xA5));
    std::vector<Pel> padU(strideC * ch, Pel(0xA5));
    std::vector<Pel> padV(strideC * ch, Pel(0xA5));

    for (Int y = 0; y < h; ++y)
    {
      for (Int x = 0; x < w; ++x)
      {
        const Pel v = static_cast<Pel>(((((x / 8) ^ (y / 8)) & 1) ? 210 : 40) + ((x * 7 + y * 11) & 31));
        tightY[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = v;
        padY[static_cast<size_t>(y) * strideY + static_cast<size_t>(x)]                   = v;
      }
    }
    for (UInt y = 0; y < ch; ++y)
    {
      for (UInt x = 0; x < cw; ++x)
      {
        const Pel u = static_cast<Pel>((92 + x * 3 + y * 5) & 0xFF);
        const Pel v = static_cast<Pel>((164 - x * 2 + y * 3) & 0xFF);
        tightU[y * cw + x]      = u;
        tightV[y * cw + x]      = v;
        padU[y * strideC + x]   = u;
        padV[y * strideC + x]   = v;
      }
    }

    auto runWithOrg = [&](const std::array<CPelBuf, MAX_NUM_COMPONENT>& org, Picture& outRec)
    {
      EncLib      enc;
      std::string errMsg;
      TEST_CHECK(enc.init(cfg, &errMsg));
      std::vector<NalUnitPacket> au;
      EncFrameStats              stats;
      enc.encodePicture(0, org, au, outRec, &stats);
      TEST_CHECK(!au.empty());
      TEST_CHECK(stats.bits > 0u);
      std::vector<uint8_t> flat;
      for (const auto& pkt : au)
      {
        flat.insert(flat.end(), pkt.nalUnitData.begin(), pkt.nalUnitData.end());
      }
      enc.destroy();
      return flat;
    };

    const std::array<CPelBuf, MAX_NUM_COMPONENT> tightOrg = {
      CPelBuf(tightY.data(), w, w, h),
      CPelBuf(tightU.data(), cw, cw, ch),
      CPelBuf(tightV.data(), cw, cw, ch),
    };
    const std::array<CPelBuf, MAX_NUM_COMPONENT> padOrg = {
      CPelBuf(padY.data(), static_cast<ptrdiff_t>(strideY), w, h),
      CPelBuf(padU.data(), static_cast<ptrdiff_t>(strideC), cw, ch),
      CPelBuf(padV.data(), static_cast<ptrdiff_t>(strideC), cw, ch),
    };

    Picture    recTight;
    Picture    recPad;
    const auto bsTight = runWithOrg(tightOrg, recTight);
    const auto bsPad   = runWithOrg(padOrg, recPad);
    TEST_CHECK(bsTight == bsPad);
    for (ComponentID comp : { COMPONENT_Y, COMPONENT_Cb, COMPONENT_Cr })
    {
      const CPelBuf a = recTight.recBuf(comp);
      const CPelBuf b = recPad.recBuf(comp);
      TEST_CHECK(a.width == b.width && a.height == b.height);
      for (UInt y = 0; y < a.height; ++y)
      {
        TEST_CHECK(std::memcmp(a.row(y), b.row(y), static_cast<size_t>(a.width) * sizeof(Pel)) == 0);
      }
    }
  }

  // TestSAODisableAtPictureLevel=1 + SAO=1 must fail fast on --mode=fast and keep 2-pass behavior on --mode=exact
  {
    std::string errMsg;
    EncCfg      fastBad;
    fastBad.mode                        = EncMode::Fast;
    fastBad.sourceWidth                 = 128;
    fastBad.sourceHeight                = 128;
    fastBad.useSAO                      = true;
    fastBad.testSAODisableAtPictureLevel = true;
    TEST_CHECK(!validateEncCfg(fastBad, errMsg));
    TEST_CHECK(!errMsg.empty());

    EncLib badEnc;
    errMsg.clear();
    TEST_CHECK(!badEnc.init(fastBad, &errMsg));
    TEST_CHECK(!errMsg.empty());

    EncCfg fastSaoOff = fastBad;
    fastSaoOff.useSAO = false;
    TEST_CHECK(validateEncCfg(fastSaoOff, errMsg));

    EncCfg exactCfg;
    exactCfg.mode                        = EncMode::Exact;
    exactCfg.sourceWidth                 = 64;
    exactCfg.sourceHeight                = 64;
    exactCfg.framesToBeEncoded           = 1;
    exactCfg.qp                          = 32;
    exactCfg.useSAO                      = true;
    exactCfg.testSAODisableAtPictureLevel = true;

    EncLib exactEnc;
    TEST_CHECK(exactEnc.init(exactCfg, &errMsg));
    std::vector<Pel>                             flatY(64u * 64u, Pel(128));
    std::vector<Pel>                             flatC(32u * 32u, Pel(128));
    const std::array<CPelBuf, MAX_NUM_COMPONENT> flatOrg = {
      CPelBuf(flatY.data(), 64, 64u, 64u),
      CPelBuf(flatC.data(), 32, 32u, 32u),
      CPelBuf(flatC.data(), 32, 32u, 32u),
    };
    std::vector<NalUnitPacket> au;
    Picture                    exactRec;
    EncFrameStats              stats;
    exactEnc.encodePicture(0, flatOrg, au, exactRec, &stats);
    TEST_CHECK(!exactRec.slice(0).getSaoEnabledFlag(CHANNEL_TYPE_LUMA));
    TEST_CHECK(!exactRec.slice(0).getSaoEnabledFlag(CHANNEL_TYPE_CHROMA));
    exactEnc.destroy();
  }
}

void testFastModeZeroPerCtuHeapAlloc()
{
  // Part 1: Direct per-CTU FlatEncCu + PCS publish/traverse + CABACWriter::codeIntraCtu must do 0 heap allocs.
  auto runDirectCtuCase = [](UInt log2DiffMaxMinCu, UInt tuLog2Max, Int qp)
  {
    SequenceParams sps;
    sps.picWidth                      = 64;
    sps.picHeight                     = 64;
    sps.ctuWidth                      = 64u;
    sps.ctuHeight                     = 64u;
    sps.bitDepths.recon[CHANNEL_TYPE_LUMA]   = 8;
    sps.bitDepths.recon[CHANNEL_TYPE_CHROMA] = 8;
    sps.log2DiffMaxMinCodingBlockSize = log2DiffMaxMinCu;
    sps.maxTotalCUDepth               = 4u;
    sps.quadtreeTULog2MinSize         = 2u;
    sps.quadtreeTULog2MaxSize         = tuLog2Max;
    sps.quadtreeTUMaxDepthIntra       = 1u;
    sps.useSAO                        = false;
    sps.useStrongIntraSmoothing       = true;

    PictureParams pps;
    pps.signDataHidingEnabled         = true;
    pps.useTransformSkip              = true;
    pps.log2MaxTransformSkipBlockSize = 2u;

    Slice slice;
    slice.sps                          = sps;
    slice.pps                          = pps;
    slice.sliceType                    = I_SLICE;
    slice.sliceQp                      = qp;
    slice.sliceSegmentCurEndCtuTsAddr  = 1u;

    Picture pic;
    pic.createStreaming(sps, pps);
    pic.slices.assign(1u, slice);
    pic.ctuSliceIdx.assign(pic.numCtus, 0u);

    TrQuant trQuant;
    trQuant.init(1u << tuLog2Max, false, false, false, true);
    trQuant.setUseScalingList(false);
    trQuant.setFlatScalingList(sps.maxLog2TrDynamicRange, sps.bitDepths);

    StaticRateTable rateTable;
    rateTable.initForIntraQp(qp);

    FlatEncCu       flatEncCu(trQuant, rateTable, false);
    BinEncoder      binEncoder;
    OutputBitstream bs;
    bs.getFIFO().reserve(65536u);
    CABACWriter writer(binEncoder);

    std::vector<Pel> orgY(64u * 64u);
    std::vector<Pel> orgU(32u * 32u, Pel(120));
    std::vector<Pel> orgV(32u * 32u, Pel(140));
    for (UInt y = 0; y < 64u; ++y)
    {
      for (UInt x = 0; x < 64u; ++x)
      {
        orgY[y * 64u + x] = static_cast<Pel>(((((x >> 2) + (y >> 2)) & 1u) != 0u) ? (220 - (x & 3u) * 7u) : (24 + (y & 3u) * 5u));
      }
    }
    const std::array<CPelBuf, MAX_NUM_COMPONENT> orgFrame = {
      CPelBuf(orgY.data(), 64, 64u, 64u),
      CPelBuf(orgU.data(), 32, 32u, 32u),
      CPelBuf(orgV.data(), 32, 32u, 32u),
    };

    // Warmup BinEncoder/CABACWriter once before measuring.
    writer.initBitstream(&bs);
    writer.initCtxModels(slice);
    writer.start();

    uint64_t allocCount = 0;
#ifndef EDABK_HAS_ASAN
    g_testAllocCount  = 0;
    g_testTrackAllocs = true;
#endif
    flatEncCu.compressCtuStreaming(pic, 0u, slice, orgFrame, IntraStreamRefs{});
    uint32_t leafCount = 0u;
    pic.pcs.traverseCtuLeaves(0u, [&](const CodingUnit& cu, bool) {
      TEST_CHECK(cu.ctuRsAddr == 0u);
      ++leafCount;
    });
    writer.codeIntraCtu(pic, 0u, slice);
    writer.codeTerminatingBit(1u);
    writer.codeSliceFinish();
    bs.writeByteAlignment();
#ifndef EDABK_HAS_ASAN
    g_testTrackAllocs = false;
    allocCount        = g_testAllocCount;
#endif
    TEST_CHECK(leafCount > 0u);
    TEST_CHECK(allocCount == 0u);
    TEST_CHECK(bs.getNumberOfWrittenBits() > 0u);
  };

  runDirectCtuCase(3u, 5u, 32);
  runDirectCtuCase(0u, 2u, 0); // MaxPartitionDepth=1 + tuLog2Max=2 forces all 341 RQT nodes at QP=0

  // Part 2: End-to-end EncLib::encodePicture scaling invariance and worst-case QP=0 stress
  // (both poc=0 and poc=1 must not trigger content-dependent CABAC reallocations).
  auto fillPatternYuv = [](Int               w,
                           Int               h,
                           bool              randomNoise,
                           uint32_t          seed,
                           std::vector<Pel>& yBuf,
                           std::vector<Pel>& uBuf,
                           std::vector<Pel>& vBuf)
  {
    const UInt cw = static_cast<UInt>(w) >> 1;
    const UInt ch = static_cast<UInt>(h) >> 1;
    yBuf.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    uBuf.resize(static_cast<size_t>(cw) * ch);
    vBuf.resize(static_cast<size_t>(cw) * ch);

    if (randomNoise)
    {
      uint32_t state = seed != 0u ? seed : 1u;
      auto     nextByte = [&state]() -> Pel
      {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<Pel>(state & 0xFFu);
      };
      for (Pel& p : yBuf)
      {
        p = nextByte();
      }
      for (Pel& p : uBuf)
      {
        p = nextByte();
      }
      for (Pel& p : vBuf)
      {
        p = nextByte();
      }
      return;
    }

    for (Int y = 0; y < h; ++y)
    {
      for (Int x = 0; x < w; ++x)
      {
        yBuf[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
          static_cast<Pel>(((((x >> 3) ^ (y >> 3)) & 1) ? 210 : 30) + ((x * 3 + y * 5) & 15));
      }
    }
    std::fill(uBuf.begin(), uBuf.end(), Pel(112));
    std::fill(vBuf.begin(), vBuf.end(), Pel(148));
  };

  struct FrameAllocPair
  {
    uint64_t poc0   = 0;
    uint64_t poc1   = 0;
    size_t   au0    = 0;
    size_t   au1    = 0;
    size_t   slices0 = 0;
    size_t   slices1 = 0;
  };

  auto measureFramesAllocs = [&](const EncCfg& baseCfg, bool randomNoise) -> FrameAllocPair
  {
    EncLib      enc;
    std::string errMsg;
    TEST_CHECK(enc.init(baseCfg, &errMsg));

    const Int        w  = baseCfg.sourceWidth;
    const Int        h  = baseCfg.sourceHeight;
    const UInt       cw = static_cast<UInt>(w) >> 1;
    const UInt       ch = static_cast<UInt>(h) >> 1;
    std::vector<Pel> yBuf;
    std::vector<Pel> uBuf;
    std::vector<Pel> vBuf;

    std::vector<NalUnitPacket> au;
    au.reserve(64u);
    Picture        rec;
    EncFrameStats  stats;
    FrameAllocPair out;

    fillPatternYuv(w, h, randomNoise, 42u, yBuf, uBuf, vBuf);
    std::array<CPelBuf, MAX_NUM_COMPONENT> org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };
#ifndef EDABK_HAS_ASAN
    g_testAllocCount  = 0;
    g_testTrackAllocs = true;
#endif
    enc.encodePicture(0, org, au, rec, &stats);
#ifndef EDABK_HAS_ASAN
    g_testTrackAllocs = false;
    out.poc0          = g_testAllocCount;
#endif
    TEST_CHECK(!au.empty() && stats.bits > 0u);
    out.au0     = au.size();
    out.slices0 = rec.slices.size();

    au.clear();
    fillPatternYuv(w, h, randomNoise, 43u, yBuf, uBuf, vBuf);
    org = {
      CPelBuf(yBuf.data(), static_cast<ptrdiff_t>(w), static_cast<UInt>(w), static_cast<UInt>(h)),
      CPelBuf(uBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
      CPelBuf(vBuf.data(), static_cast<ptrdiff_t>(cw), cw, ch),
    };
#ifndef EDABK_HAS_ASAN
    g_testAllocCount  = 0;
    g_testTrackAllocs = true;
#endif
    enc.encodePicture(1, org, au, rec, &stats);
#ifndef EDABK_HAS_ASAN
    g_testTrackAllocs = false;
    out.poc1          = g_testAllocCount;
#endif
    TEST_CHECK(!au.empty() && stats.bits > 0u);
    out.au1     = au.size();
    out.slices1 = rec.slices.size();

    enc.destroy();
    return out;
  };

  auto makeFastCfg = [](Int w, Int h, Int qp) -> EncCfg
  {
    EncCfg cfg;
    cfg.mode                 = EncMode::Fast;
    cfg.sourceWidth          = w;
    cfg.sourceHeight         = h;
    cfg.framesToBeEncoded    = 2;
    cfg.qp                   = qp;
    cfg.useSAO               = true;
    cfg.saoLcuBoundary       = true;
    cfg.reWriteParamSetsFlag = false;
    return cfg;
  };

  // Scaling invariance (checkerboard QP=22) at poc=1
  const FrameAllocPair a1Ctu   = measureFramesAllocs(makeFastCfg(64, 64, 22), false);
  const FrameAllocPair a16Ctus = measureFramesAllocs(makeFastCfg(256, 256, 22), false);
  TEST_CHECK(a16Ctus.poc1 == a1Ctu.poc1);

  EncCfg tile2x2Small                      = makeFastCfg(512, 256, 22);
  tile2x2Small.tileUniformSpacing         = true;
  tile2x2Small.numTileColumnsMinus1       = 1;
  tile2x2Small.numTileRowsMinus1          = 1;
  tile2x2Small.lfCrossTileBoundaryFlag    = true;
  EncCfg tile2x2Large                     = tile2x2Small;
  tile2x2Large.sourceHeight               = 512;
  const FrameAllocPair a32CtusTile        = measureFramesAllocs(tile2x2Small, false);
  const FrameAllocPair a64CtusTile        = measureFramesAllocs(tile2x2Large, false);
  TEST_CHECK(a64CtusTile.poc1 == a32CtusTile.poc1);

  // V05 / F12 stress 1: Random noise QP=0 on 1024x256 uniform 2x1 (8+8) vs uneven 2x1 (12+4) vs extreme (15+1).
  EncCfg tile2x1Even                   = makeFastCfg(1024, 256, 0);
  tile2x1Even.tileUniformSpacing       = false;
  tile2x1Even.numTileColumnsMinus1     = 1;
  tile2x1Even.numTileRowsMinus1        = 0;
  tile2x1Even.tileColumnWidthArray     = { 8 };
  tile2x1Even.lfCrossTileBoundaryFlag  = false;
  const FrameAllocPair evenFlat        = measureFramesAllocs(tile2x1Even, false);
  const FrameAllocPair evenNoise       = measureFramesAllocs(tile2x1Even, true);
  TEST_CHECK(evenNoise.poc0 == evenFlat.poc0);
  TEST_CHECK(evenNoise.poc1 == evenFlat.poc1);

  EncCfg tile2x1Uneven                 = tile2x1Even;
  tile2x1Uneven.tileColumnWidthArray   = { 12 };
  const FrameAllocPair unevenFlat      = measureFramesAllocs(tile2x1Uneven, false);
  const FrameAllocPair unevenNoise     = measureFramesAllocs(tile2x1Uneven, true);
  TEST_CHECK(unevenNoise.poc0 == unevenFlat.poc0);
  TEST_CHECK(unevenNoise.poc1 == unevenFlat.poc1);

  // HEVC-valid extreme tile asymmetry (minTileW=4 CTUs, minTileH=1 CTU):
  // 1024x512 (16x8 CTUs) split into (12,4) x (7,1) -> 84 CTUs (largest) vs 4 CTUs (smallest).
  EncCfg tile2x2Extreme                = makeFastCfg(1024, 512, 0);
  tile2x2Extreme.tileUniformSpacing    = false;
  tile2x2Extreme.numTileColumnsMinus1  = 1;
  tile2x2Extreme.numTileRowsMinus1     = 1;
  tile2x2Extreme.tileColumnWidthArray  = { 12 };
  tile2x2Extreme.tileRowHeightArray    = { 7 };
  tile2x2Extreme.lfCrossTileBoundaryFlag = false;
  const FrameAllocPair extremeFlat     = measureFramesAllocs(tile2x2Extreme, false);
  const FrameAllocPair extremeNoise    = measureFramesAllocs(tile2x2Extreme, true);
  TEST_CHECK(extremeNoise.poc0 == extremeFlat.poc0);
  TEST_CHECK(extremeNoise.poc1 == extremeFlat.poc1);

  // V05 stress 2: WPP multi-row at QP=0 (random noise vs flat, and scaling invariance across width).
  EncCfg wpp256             = makeFastCfg(256, 256, 0);
  wpp256.waveFrontSynchro   = 1;
  EncCfg wpp512             = makeFastCfg(512, 256, 0);
  wpp512.waveFrontSynchro   = 1;
  const FrameAllocPair wpp256Flat  = measureFramesAllocs(wpp256, false);
  const FrameAllocPair wpp256Noise = measureFramesAllocs(wpp256, true);
  const FrameAllocPair wpp512Flat  = measureFramesAllocs(wpp512, false);
  const FrameAllocPair wpp512Noise = measureFramesAllocs(wpp512, true);
  TEST_CHECK(wpp256Noise.poc0 == wpp256Flat.poc0);
  TEST_CHECK(wpp256Noise.poc1 == wpp256Flat.poc1);
  TEST_CHECK(wpp512Noise.poc0 == wpp512Flat.poc0);
  TEST_CHECK(wpp512Noise.poc1 == wpp512Flat.poc1);
  TEST_CHECK(wpp512Noise.poc1 == wpp256Noise.poc1);

  // V05 stress 3: Multi-Slice at QP=0 (SliceMode=1 fixed CTU count, SliceMode=3 tile-aligned slices).
  EncCfg msCtuCfg         = makeFastCfg(256, 256, 0);
  msCtuCfg.sliceMode      = 1;
  msCtuCfg.sliceArgument  = 4;
  const FrameAllocPair msCtuFlat  = measureFramesAllocs(msCtuCfg, false);
  const FrameAllocPair msCtuNoise = measureFramesAllocs(msCtuCfg, true);
  TEST_CHECK(msCtuNoise.slices0 == 4u && msCtuNoise.slices1 == 4u);
  TEST_CHECK(msCtuNoise.poc0 == msCtuFlat.poc0);
  TEST_CHECK(msCtuNoise.poc1 == msCtuFlat.poc1);

  EncCfg msTileCfg                   = tile2x2Extreme;
  msTileCfg.sliceMode                = 3;
  msTileCfg.sliceArgument            = 1;
  const FrameAllocPair msTileFlat    = measureFramesAllocs(msTileCfg, false);
  const FrameAllocPair msTileNoise   = measureFramesAllocs(msTileCfg, true);
  TEST_CHECK(msTileNoise.slices0 == 4u && msTileNoise.slices1 == 4u);
  TEST_CHECK(msTileNoise.poc0 == msTileFlat.poc0);
  TEST_CHECK(msTileNoise.poc1 == msTileFlat.poc1);
}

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
    TEST_CHECK(bc.tuCountBySize[0] == 0u && bc.tuCountBySize[1] == 0u &&
               bc.tuCountBySize[2] == 80u && bc.tuCountBySize[3] == 16u);
    TEST_CHECK(bc.maxTuCountBySizePerCtu[2] == 80u && bc.maxTuCountBySizePerCtu[3] == 16u);
    TEST_CHECK(bc.maxTuCallsPerCtu == 96u);
    TEST_CHECK(bc.maxTuSamplesPerCtu == 36864ull); // 16*1024 + 80*256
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
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return static_cast<Pel>(state & 0xFFu);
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
    TEST_CHECK(bc.tuCountBySize[2] == 112u);
    TEST_CHECK(bc.tuCountBySize[1] == 352u);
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
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return static_cast<Pel>(state & 0xFFu);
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
    TEST_CHECK(bc.stage1SatdSamples == 7u * 5u * 4096u);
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
      if (a.isValid(s) && (a.angModes[s] != b.angModes[s] || a.satd[s] != b.satd[s]))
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
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return static_cast<Pel>(state & 0xFFu);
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
        TEST_CHECK(cleanTable.satd[slot][DC_IDX] > 0u);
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
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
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
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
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
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      return static_cast<Pel>(rng & 0xFFu);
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
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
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
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return static_cast<Pel>(state & 0xFFu);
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
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      return static_cast<Pel>(rng & 0xFFu);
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

} // namespace

int main()
{
  testCase1NxN8x8Chroma420();
  testCase3OverwriteAndCrossCtu();
  testCtuTopBoundaryMpmRule();
  testCabacEstimatorAndResetBits();
  testBinEncoderVlcAndNalRoundtrip();
  testStandaloneEncLibDeterminism();
  testNonDefaultCuTuGeometryEncode();
  testEncAppCfgScopeValidation();
  testEncLibInitReleaseValidation();
  testConcurrentEncLibMultiThread();
  testFlatEncCuDeterminismAndBitWidthInvariants();
  testFixedPointRdCostTables();
  testFixedPointQuantIntRdoqAndQp0Ubsan();
  testHeaderRateTable();
  testStaticRateEstimatorAndFixedPointSao();
  testTilesWppAndMultiSlice();
  testFastModeNxNRqtFrameReuseAndEmptyInput();
  testSaoOffsetSubBlockEquivalence();
  testCtuStreamingAllConfigs();
  testFastModeZeroPerCtuHeapAlloc();
  testFastRmdGradientEdgeCases();
  testPreAnalysisDecouplingAndGradientRmd();
  testSaoDivFreeRamShrinkAndDspRdCost();
  testParallelRdoqModesAndTsGating();
  testWorstCaseBinByteSafetyValve();
  testHardeningBoundsChroma400AndChromaTsCausality();
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  testBenchCountersExactGeometry();
  testBenchCountersCabacAndTileImbalance();
#endif
  std::cout << "ModelTests: ALL PASSED" << std::endl;
  return 0;
}
