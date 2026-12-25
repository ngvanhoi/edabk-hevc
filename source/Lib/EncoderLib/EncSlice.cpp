/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "EncSlice.h"

#include "CABACWriter.h"
#include "EncCu.h"
#include "CommonLib/BenchCounters.h"
#include "CommonLib/BitStream.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/Picture.h"
#include "CommonLib/Slice.h"

#include <cassert>

void EncSlice::compressSlice(Picture& pic, size_t sliceIdx, EncCu& encCu, CabacRdState& cabacRd)
{
  Slice& slice = pic.slice(sliceIdx);
  slice.substreamSizes.clear();

  const UInt startCtuTsAddr          = slice.sliceSegmentCurStartCtuTsAddr;
  const UInt boundingCtuTsAddr       = slice.sliceSegmentCurEndCtuTsAddr;
  const UInt frameWidthInCtus        = pic.widthInCtus;
  const bool depSliceSegmentsEnabled = slice.pps.dependentSliceSegmentsEnabled;
  const bool wavefrontsEnabled       = slice.pps.entropyCodingSyncEnabled;

  CABACWriter(cabacRd.levels[0][CI_CURR_BEST]).initCtxModels(slice);

  if (depSliceSegmentsEnabled)
  {
    const UInt      ctuRsAddr            = pic.ctuTsToRsAddrMap[startCtuTsAddr];
    const TileInfo& currentTile          = pic.tiles[pic.tileIdxMap[ctuRsAddr]];
    const UInt      firstCtuRsAddrOfTile = currentTile.firstCtuRsAddr;

    if (slice.dependentSliceSegmentFlag && ctuRsAddr != firstCtuRsAddrOfTile)
    {
      if (currentTile.widthInCtus >= 2u || !wavefrontsEnabled)
      {
        cabacRd.levels[0][CI_CURR_BEST].loadContexts(m_lastSliceSegmentEndCtx);
      }
    }
  }

  for (UInt ctuTsAddr = startCtuTsAddr; ctuTsAddr < boundingCtuTsAddr; ++ctuTsAddr)
  {
    const UInt      ctuRsAddr            = pic.ctuTsToRsAddrMap[ctuTsAddr];
    const TileInfo& currentTile          = pic.tiles[pic.tileIdxMap[ctuRsAddr]];
    const UInt      firstCtuRsAddrOfTile = currentTile.firstCtuRsAddr;
    const UInt      tileXPosInCtus       = firstCtuRsAddrOfTile % frameWidthInCtus;
    const UInt      ctuXPosInCtus        = ctuRsAddr % frameWidthInCtus;

    if (ctuRsAddr == firstCtuRsAddrOfTile)
    {
      CABACWriter(cabacRd.levels[0][CI_CURR_BEST]).initCtxModels(slice);
    }
    else if (ctuXPosInCtus == tileXPosInCtus && wavefrontsEnabled)
    {
      CABACWriter(cabacRd.levels[0][CI_CURR_BEST]).initCtxModels(slice);
      if ((ctuRsAddr / frameWidthInCtus) > 0u && ((ctuRsAddr % frameWidthInCtus + 1u) < frameWidthInCtus))
      {
        const UInt   trRsAddr = ctuRsAddr - frameWidthInCtus + 1u;
        const Slice& trSlice  = pic.sliceForCtu(trRsAddr);
        if (trSlice.sliceCurStartCtuTsAddr == slice.sliceCurStartCtuTsAddr &&
            pic.tileIdxMap[trRsAddr] == pic.tileIdxMap[ctuRsAddr])
        {
          cabacRd.levels[0][CI_CURR_BEST].loadContexts(m_entropySyncCtx);
        }
      }
    }

    cabacRd.goOn.init(nullptr);
    cabacRd.goOn.resetBits();
    cabacRd.goOn.load(cabacRd.levels[0][CI_CURR_BEST]);
    cabacRd.goOn.setBinCountingEnableFlag(true);

    encCu.compressCtu(pic, ctuRsAddr, slice, cabacRd);

    cabacRd.levels[0][CI_CURR_BEST].init(nullptr);
    cabacRd.levels[0][CI_CURR_BEST].setBinCountingEnableFlag(true);
    cabacRd.levels[0][CI_CURR_BEST].resetBits();
    cabacRd.levels[0][CI_CURR_BEST].setBinsCoded(0);

    countCtuBits(pic, ctuRsAddr, slice, cabacRd.levels[0][CI_CURR_BEST]);

    cabacRd.levels[0][CI_CURR_BEST].setBinCountingEnableFlag(false);

    if (ctuXPosInCtus == tileXPosInCtus + 1u && wavefrontsEnabled)
    {
      m_entropySyncCtx.loadContexts(cabacRd.levels[0][CI_CURR_BEST]);
    }
  }
}

void EncSlice::countCtuBits(const Picture& pic, UInt ctuRsAddr, const Slice& slice, BinEncIf& coder) const
{
  CABACWriter writer(coder);
  writer.codeIntraCtu(pic, ctuRsAddr, slice);
}

void EncSlice::beginSliceEncode(Picture& pic, size_t sliceIdx, BinEncoder& binEncoder)
{
  Slice& slice = pic.slice(sliceIdx);
  slice.substreamSizes.clear();

  const UInt startCtuTsAddr          = slice.sliceSegmentCurStartCtuTsAddr;
  const bool depSliceSegmentsEnabled = slice.pps.dependentSliceSegmentsEnabled;
  const bool wavefrontsEnabled       = slice.pps.entropyCodingSyncEnabled;

  CABACWriter sliceWriter(binEncoder);
  sliceWriter.initCtxModels(slice);

  binEncoder.setBinCountingEnableFlag(true);
  binEncoder.setBinsCoded(0);

  if (depSliceSegmentsEnabled)
  {
    const UInt      ctuRsAddr            = pic.ctuTsToRsAddrMap[startCtuTsAddr];
    const UInt      currentTileIdx       = pic.tileIdxMap[ctuRsAddr];
    const TileInfo& currentTile          = pic.tiles[currentTileIdx];
    const UInt      firstCtuRsAddrOfTile = currentTile.firstCtuRsAddr;

    if (slice.dependentSliceSegmentFlag && ctuRsAddr != firstCtuRsAddrOfTile)
    {
      if (currentTile.widthInCtus >= 2u || !wavefrontsEnabled)
      {
        binEncoder.loadContexts(m_lastSliceSegmentEndCtx);
      }
    }
  }
}

void EncSlice::encodeSingleCtu(Picture&           pic,
                               Slice&             slice,
                               UInt               ctuTsAddr,
                               const SAOBlkParam* curSaoParam,
                               BinEncoder&        binEncoder,
                               OutputBitstream*   substreams)
{
  const UInt startCtuTsAddr    = slice.sliceSegmentCurStartCtuTsAddr;
  const UInt boundingCtuTsAddr = slice.sliceSegmentCurEndCtuTsAddr;
  const UInt frameWidthInCtus  = pic.widthInCtus;
  const bool wavefrontsEnabled = slice.pps.entropyCodingSyncEnabled;
  const Int  numValidComps     = static_cast<Int>(getNumberValidComponents(pic.chromaFormat));

  const UInt      ctuRsAddr            = pic.ctuTsToRsAddrMap[ctuTsAddr];
  const TileInfo& currentTile          = pic.tiles[pic.tileIdxMap[ctuRsAddr]];
  const UInt      firstCtuRsAddrOfTile = currentTile.firstCtuRsAddr;
  const UInt      tileXPosInCtus       = firstCtuRsAddrOfTile % frameWidthInCtus;
  const UInt      tileYPosInCtus       = firstCtuRsAddrOfTile / frameWidthInCtus;
  const UInt      ctuXPosInCtus        = ctuRsAddr % frameWidthInCtus;
  const UInt      ctuYPosInCtus        = ctuRsAddr / frameWidthInCtus;
  const UInt      uiSubStrm            = pic.substreamForCtuAddr(ctuRsAddr, true, slice);

  CABACWriter sliceWriter(binEncoder);
  sliceWriter.initBitstream(&substreams[uiSubStrm]);

  if (ctuRsAddr == firstCtuRsAddrOfTile)
  {
    if (ctuTsAddr != startCtuTsAddr)
    {
      sliceWriter.initCtxModels(slice);
    }
  }
  else if (ctuXPosInCtus == tileXPosInCtus && wavefrontsEnabled)
  {
    if (ctuTsAddr != startCtuTsAddr)
    {
      sliceWriter.initCtxModels(slice);
    }
    if (ctuYPosInCtus > 0 && ((ctuRsAddr % frameWidthInCtus + 1u) < frameWidthInCtus))
    {
      const UInt   trRsAddr = ctuRsAddr - frameWidthInCtus + 1u;
      const Slice& trSlice  = pic.sliceForCtu(trRsAddr);
      if (trSlice.sliceCurStartCtuTsAddr == slice.sliceCurStartCtuTsAddr &&
          pic.tileIdxMap[trRsAddr] == pic.tileIdxMap[ctuRsAddr])
      {
        binEncoder.loadContexts(m_entropySyncCtx);
      }
    }
  }

  EDABK_BENCH_BEGIN_CABAC_CTU(pic.tileIdxMap[ctuRsAddr]);
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  const uint64_t benchBitsBefore = static_cast<uint64_t>(binEncoder.getNumWrittenBits());
#endif

  if (slice.sps.useSAO)
  {
    bool bIsSAOSliceEnabled = false;
    Bool sliceEnabled[MAX_NUM_COMPONENT]{};
    for (Int comp = 0; comp < MAX_NUM_COMPONENT; ++comp)
    {
      const ComponentID compId = ComponentID(comp);
      sliceEnabled[compId]     = slice.getSaoEnabledFlag(toChannelType(compId)) && (comp < numValidComps);
      if (sliceEnabled[compId])
      {
        bIsSAOSliceEnabled = true;
      }
    }
    if (bIsSAOSliceEnabled)
    {
      SAOBlkParam        saoBlkParam     = (curSaoParam != nullptr) ? *curSaoParam : pic.saoBlkParams[ctuRsAddr];
      const Int          rx              = Int(ctuRsAddr % frameWidthInCtus);
      const Int          ry              = Int(ctuRsAddr / frameWidthInCtus);
      const bool         leftMergeAvail  = (rx > 0) && pic.getSAOMergeAvailability(Int(ctuRsAddr), Int(ctuRsAddr - 1u));
      const bool         aboveMergeAvail = (ry > 0) && pic.getSAOMergeAvailability(Int(ctuRsAddr), Int(ctuRsAddr - frameWidthInCtus));

      sliceWriter.codeSAOBlkParam(saoBlkParam, slice.sps.bitDepths, sliceEnabled, leftMergeAvail, aboveMergeAvail);
    }
  }

  sliceWriter.codeIntraCtu(pic, ctuRsAddr, slice);

  if (ctuXPosInCtus == tileXPosInCtus + 1u && wavefrontsEnabled)
  {
    m_entropySyncCtx.loadContexts(binEncoder);
  }

#ifdef EDABK_ENABLE_BENCH_COUNTERS
  bool benchTerminatedSubstream = false;
#endif
  if (ctuTsAddr + 1u == boundingCtuTsAddr ||
      (ctuXPosInCtus + 1u == tileXPosInCtus + currentTile.widthInCtus &&
       (ctuYPosInCtus + 1u == tileYPosInCtus + currentTile.heightInCtus || wavefrontsEnabled)))
  {
    sliceWriter.codeTerminatingBit(1);
    sliceWriter.codeSliceFinish();
    substreams[uiSubStrm].writeByteAlignment();
#ifdef EDABK_ENABLE_BENCH_COUNTERS
    benchTerminatedSubstream = true;
#endif

    if (ctuTsAddr + 1u != boundingCtuTsAddr)
    {
      slice.addSubstreamSize((substreams[uiSubStrm].getNumberOfWrittenBits() >> 3) +
                             substreams[uiSubStrm].countStartCodeEmulations());
    }
  }
#ifdef EDABK_ENABLE_BENCH_COUNTERS
  {
    // After finish()+writeByteAlignment(), substreams holds all flushed bits with 0 buffered.
    const uint64_t benchBitsAfter = benchTerminatedSubstream
                                      ? static_cast<uint64_t>(substreams[uiSubStrm].getNumberOfWrittenBits())
                                      : static_cast<uint64_t>(binEncoder.getNumWrittenBits());
    const uint64_t benchCtuBytes =
      (benchBitsAfter >= benchBitsBefore) ? ((benchBitsAfter - benchBitsBefore + 7u) >> 3) : 0u;
    EDABK_BENCH_END_CABAC_CTU(benchCtuBytes);
  }
#endif
}

void EncSlice::finishSliceEncode(Slice& slice, BinEncoder& binEncoder, UInt& numBinsCoded)
{
  if (slice.pps.dependentSliceSegmentsEnabled)
  {
    m_lastSliceSegmentEndCtx.loadContexts(binEncoder);
  }
  slice.encCABACTableIdx = slice.sliceType;
  numBinsCoded           = binEncoder.getBinsCoded();
  binEncoder.uninit();
}

void EncSlice::encodeSlice(Picture&         pic,
                           size_t           sliceIdx,
                           BinEncoder&      binEncoder,
                           OutputBitstream* substreams,
                           UInt&            numBinsCoded)
{
  Slice& slice = pic.slice(sliceIdx);
  beginSliceEncode(pic, sliceIdx, binEncoder);
  numBinsCoded = 0;

  const UInt startCtuTsAddr    = slice.sliceSegmentCurStartCtuTsAddr;
  const UInt boundingCtuTsAddr = slice.sliceSegmentCurEndCtuTsAddr;
  for (UInt ctuTsAddr = startCtuTsAddr; ctuTsAddr < boundingCtuTsAddr; ++ctuTsAddr)
  {
    encodeSingleCtu(pic, slice, ctuTsAddr, nullptr, binEncoder, substreams);
  }

  finishSliceEncode(slice, binEncoder, numBinsCoded);
}
