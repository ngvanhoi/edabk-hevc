// Standalone HEVC All-Intra Main syntax & RDO bit estimation driven by
// PictureCodingStructure / CodingUnit through BinEncIf and Contexts.
#include "CABACWriter.h"

#include "CommonLib/BenchCounters.h"
#include "CommonLib/ChromaFormat.h"
#include "CommonLib/ContextModelling.h"
#include "CommonLib/ContextTables.h"
#include "CommonLib/Picture.h"
#include "CommonLib/PictureCodingStructure.h"
#include "CommonLib/Rom.h"
#include "CommonLib/SampleAdaptiveOffset.h"
#include "CommonLib/Slice.h"
#include "CommonLib/UnitTools.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace
{
CCoeffBuf lookupPcsCoeff(const void* ctx, const RQTNode& node, ComponentID comp)
{
  const auto* pcs = static_cast<const PictureCodingStructure*>(ctx);
  return pcs->tbCoeffs(comp, node.tb[comp]);
}

CCoeffBuf lookupCandidateCoeff(const void* ctx, const RQTNode& node, ComponentID comp)
{
  const auto* coeffs = static_cast<const IntraCoeffSource*>(ctx);
  const auto& slot   = node.tb[comp];
  if (coeffs->useRealCoeff)
  {
    return CCoeffBuf(coeffs->realCoeff[comp] + slot.coeffOffset, ptrdiff_t(slot.tbSize.width), slot.tbSize);
  }
  const UInt log2Layer = (isChroma(comp) && node.isSplit) ? 2u : (g_aucConvertToBit[node.lumaArea.width] + 2u);
  const UInt qtLayer   = coeffs->log2MaxTuSize - log2Layer;
  return CCoeffBuf(coeffs->tempCoeff[comp][qtLayer] + slot.coeffOffset, ptrdiff_t(slot.tbSize.width), slot.tbSize);
}

UInt countNonZeroCoeffs(const TCoeff* coeff, UInt size)
{
  UInt count = 0;
  for (UInt i = 0; i < size; ++i)
  {
    count += (coeff[i] != 0) ? 1u : 0u;
  }
  return count;
}

uint16_t qtCbfCtxId(ChannelType chType, UInt ctx)
{
  return ContextSetCfg::QtCbf(static_cast<uint16_t>(chType * NUM_QT_CBF_CTX_PER_SET + ctx));
}
} // namespace

CABACWriter::CodingCfg CABACWriter::makeCodingCfg(const Slice& slice)
{
  CodingCfg cfg;
  cfg.extendedPrecision                    = slice.sps.extendedPrecision;
  cfg.cabacBypassAlignment                 = slice.sps.cabacBypassAlignment;
  cfg.persistentRiceAdaptation             = slice.sps.persistentRiceAdaptation;
  cfg.useTransformSkip                     = slice.pps.useTransformSkip;
  cfg.log2MaxTransformSkipBlockSize        = slice.pps.log2MaxTransformSkipBlockSize;
  cfg.signDataHidingEnabled                = slice.pps.signDataHidingEnabled;
  cfg.maxLog2TrDynRange[CHANNEL_TYPE_LUMA] = slice.sps.maxLog2TrDynamicRange[CHANNEL_TYPE_LUMA];
  cfg.maxLog2TrDynRange[CHANNEL_TYPE_CHROMA] = slice.sps.maxLog2TrDynamicRange[CHANNEL_TYPE_CHROMA];
  return cfg;
}

void CABACWriter::initCtxModels(const Slice& slice)
{
  const Int       qp        = slice.sliceQp;
  SliceType       sliceType = slice.sliceType;
  const SliceType cabacIdx  = slice.encCABACTableIdx;
  if (!slice.isIntra() && (cabacIdx == B_SLICE || cabacIdx == P_SLICE) && slice.pps.cabacInitPresent)
  {
    sliceType = cabacIdx;
  }

  m_binEncoder.getCtx().init(sliceType, qp);
  m_binEncoder.start();
}

void CABACWriter::codeSplitFlag(bool splitFlag, UInt ctx)
{
  assert(ctx < ContextSetCfg::SplitFlag.size);
  m_binEncoder.encodeBin(splitFlag ? 1u : 0u, ContextSetCfg::SplitFlag(static_cast<uint16_t>(ctx)));
}

void CABACWriter::codeTerminatingBit(UInt isLast)
{
  m_binEncoder.encodeBinTrm(isLast);
}

void CABACWriter::codeSliceFinish()
{
  m_binEncoder.finish();
}

void CABACWriter::codeTransformSubdivFlag(UInt symbol, UInt ctx)
{
  assert(ctx < ContextSetCfg::TransSubdivFlag.size);
  m_binEncoder.encodeBin(symbol, ContextSetCfg::TransSubdivFlag(static_cast<uint16_t>(ctx)));
}

void CABACWriter::codeLumaDirections(const UInt dir[4],
                                     const Int  preds[4][NUM_MOST_PROBABLE_MODES],
                                     UInt       partNum)
{
  Int predIdx[4] = { -1, -1, -1, -1 };
  for (UInt j = 0; j < partNum; ++j)
  {
    for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
    {
      if (Int(dir[j]) == preds[j][i])
      {
        predIdx[j] = Int(i);
      }
    }
    m_binEncoder.encodeBin((predIdx[j] != -1) ? 1u : 0u, ContextSetCfg::IntraLumaPredMode(0));
  }

  for (UInt j = 0; j < partNum; ++j)
  {
    if (predIdx[j] != -1)
    {
      m_binEncoder.encodeBinEP(predIdx[j] ? 1u : 0u);
      if (predIdx[j])
      {
        m_binEncoder.encodeBinEP(UInt(predIdx[j] - 1));
      }
    }
    else
    {
      std::array<Int, NUM_MOST_PROBABLE_MODES> sortedPreds{};
      for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
      {
        sortedPreds[i] = preds[j][i];
      }
      if (sortedPreds[0] > sortedPreds[1])
      {
        std::swap(sortedPreds[0], sortedPreds[1]);
      }
      if (sortedPreds[0] > sortedPreds[2])
      {
        std::swap(sortedPreds[0], sortedPreds[2]);
      }
      if (sortedPreds[1] > sortedPreds[2])
      {
        std::swap(sortedPreds[1], sortedPreds[2]);
      }

      UInt remDir = dir[j];
      for (Int i = Int(NUM_MOST_PROBABLE_MODES) - 1; i >= 0; --i)
      {
        remDir = (Int(remDir) > sortedPreds[static_cast<size_t>(i)]) ? (remDir - 1u) : remDir;
      }
      m_binEncoder.encodeBinsEP(remDir, 5);
    }
  }
}

void CABACWriter::codeChromaPredMode(const CodingUnit& cu)
{
  const bool explicitChroma = cu.chromaIntraMode != DM_CHROMA_IDX;
  m_binEncoder.encodeBin(explicitChroma ? 1u : 0u, ContextSetCfg::IntraChromaPredMode(0));
  if (explicitChroma)
  {
    std::array<UInt, 4> modes = { PLANAR_IDX, VER_IDX, HOR_IDX, DC_IDX };
    std::replace(modes.begin(), modes.end(), UInt(cu.pus[0].lumaIntraMode), 34u);
    const auto it = std::find(modes.begin(), modes.end(), cu.chromaIntraMode);
    assert(it != modes.end());
    m_binEncoder.encodeBinsEP(UInt(it - modes.begin()), 2);
  }
}

void CABACWriter::xWriteCoefRemainExGolomb(UInt  symbol,
                                           UInt& rParam,
                                           bool  useLimitedPrefixLength,
                                           Int   maxLog2TrDynamicRange)
{
  Int  codeNumber = Int(symbol);
  UInt length     = 0;

  if (codeNumber < (COEF_REMAIN_BIN_REDUCTION << rParam))
  {
    length = UInt(codeNumber) >> rParam;
    m_binEncoder.encodeBinsEP((1u << (length + 1u)) - 2u, Int(length + 1u));
    m_binEncoder.encodeBinsEP(UInt(codeNumber) % (1u << rParam), Int(rParam));
  }
  else if (useLimitedPrefixLength)
  {
    const UInt maximumPrefixLength = UInt(32 - (COEF_REMAIN_BIN_REDUCTION + maxLog2TrDynamicRange));

    UInt       prefixLength = 0;
    UInt       suffixLength = MAX_UINT;
    const UInt codeValue    = (symbol >> rParam) - COEF_REMAIN_BIN_REDUCTION;

    if (codeValue >= ((1u << maximumPrefixLength) - 1u))
    {
      prefixLength = maximumPrefixLength;
      suffixLength = UInt(maxLog2TrDynamicRange) - rParam;
    }
    else
    {
      while (codeValue > ((2u << prefixLength) - 2u))
      {
        prefixLength++;
      }
      suffixLength = prefixLength + 1u;
    }

    const UInt suffix            = codeValue - ((1u << prefixLength) - 1u);
    const UInt totalPrefixLength = prefixLength + COEF_REMAIN_BIN_REDUCTION;
    const UInt prefix            = (1u << totalPrefixLength) - 1u;
    const UInt rParamBitMask     = (1u << rParam) - 1u;

    m_binEncoder.encodeBinsEP(prefix, Int(totalPrefixLength));
    m_binEncoder.encodeBinsEP((suffix << rParam) | (symbol & rParamBitMask), Int(suffixLength + rParam));
  }
  else
  {
    length     = rParam;
    codeNumber = codeNumber - (COEF_REMAIN_BIN_REDUCTION << rParam);

    while (codeNumber >= (1 << length))
    {
      codeNumber -= (1 << (length++));
    }

    m_binEncoder.encodeBinsEP((1u << (COEF_REMAIN_BIN_REDUCTION + length + 1u - rParam)) - 2u,
                              Int(COEF_REMAIN_BIN_REDUCTION + length + 1u - rParam));
    m_binEncoder.encodeBinsEP(UInt(codeNumber), Int(length));
  }
}

void CABACWriter::codeLastSignificantXY(UInt        posX,
                                        UInt        posY,
                                        Int         width,
                                        Int         height,
                                        ComponentID component,
                                        UInt        scanIdx)
{
  if (scanIdx == SCAN_VER)
  {
    std::swap(posX, posY);
    std::swap(width, height);
  }

  const UInt groupIdxX = g_uiGroupIdx[posX];
  const UInt groupIdxY = g_uiGroupIdx[posY];

  const ChannelType chType     = toChannelType(component);
  const uint16_t    baseCtxX   = static_cast<uint16_t>(chType * NUM_CTX_LAST_FLAG_XY);
  const uint16_t    baseCtxY   = static_cast<uint16_t>(chType * NUM_CTX_LAST_FLAG_XY);

  Int blkSizeOffsetX = 0;
  Int blkSizeOffsetY = 0;
  Int shiftX         = 0;
  Int shiftY         = 0;
  getLastSignificantContextParameters(component, width, height, blkSizeOffsetX, blkSizeOffsetY, shiftX, shiftY);

  UInt ctxLast = 0;
  for (ctxLast = 0; ctxLast < groupIdxX; ++ctxLast)
  {
    m_binEncoder.encodeBin(1u, ContextSetCfg::CtxLastX(static_cast<uint16_t>(baseCtxX + blkSizeOffsetX + (ctxLast >> shiftX))));
  }
  if (groupIdxX < g_uiGroupIdx[width - 1])
  {
    m_binEncoder.encodeBin(0u, ContextSetCfg::CtxLastX(static_cast<uint16_t>(baseCtxX + blkSizeOffsetX + (ctxLast >> shiftX))));
  }

  for (ctxLast = 0; ctxLast < groupIdxY; ++ctxLast)
  {
    m_binEncoder.encodeBin(1u, ContextSetCfg::CtxLastY(static_cast<uint16_t>(baseCtxY + blkSizeOffsetY + (ctxLast >> shiftY))));
  }
  if (groupIdxY < g_uiGroupIdx[height - 1])
  {
    m_binEncoder.encodeBin(0u, ContextSetCfg::CtxLastY(static_cast<uint16_t>(baseCtxY + blkSizeOffsetY + (ctxLast >> shiftY))));
  }

  if (groupIdxX > 3u)
  {
    const UInt count = (groupIdxX - 2u) >> 1;
    posX -= g_uiMinInGroup[groupIdxX];
    for (Int i = Int(count) - 1; i >= 0; --i)
    {
      m_binEncoder.encodeBinEP((posX >> i) & 1u);
    }
  }
  if (groupIdxY > 3u)
  {
    const UInt count = (groupIdxY - 2u) >> 1;
    posY -= g_uiMinInGroup[groupIdxY];
    for (Int i = Int(count) - 1; i >= 0; --i)
    {
      m_binEncoder.encodeBinEP((posY >> i) & 1u);
    }
  }
}

void CABACWriter::codeCoeffLevels(const TCoeff*                    coeff,
                                  UInt                             width,
                                  UInt                             height,
                                  ComponentID                      compID,
                                  const CodingCfg&                 cfg,
                                  const TUEntropyCodingParameters& codingParameters,
                                  UInt                             riceIndex,
                                  bool                             beValid)
{
  UInt numSig = countNonZeroCoeffs(coeff, width * height);
  if (numSig == 0)
  {
    std::cerr << "ERROR: codeCoeffLevels called for empty TU!" << std::endl;
    assert(false);
    std::exit(1);
  }

  const ChannelType chType            = toChannelType(compID);
  const UInt        log2BlockWidth    = g_aucConvertToBit[width] + 2u;
  const UInt        log2BlockHeight   = g_aucConvertToBit[height] + 2u;
  const bool        extendedPrecision = cfg.extendedPrecision;
  const bool        alignCabacBypass  = cfg.cabacBypassAlignment;
  const Int         maxLog2TrDynRange = cfg.maxLog2TrDynRange[chType];
  const bool        useRiceAdapt      = cfg.persistentRiceAdaptation;
  UInt&             currRiceStat      = m_binEncoder.getCtx().grAdaptStat(riceIndex);

  Int  scanPosLast = -1;
  Int  posLast     = 0;
  UInt sigCoeffGroupFlag[MLS_GRP_NUM]{};

  do
  {
    posLast = Int(codingParameters.scan[++scanPosLast]);
    if (coeff[posLast] != 0)
    {
      const UInt posY   = UInt(posLast) >> log2BlockWidth;
      const UInt posX   = UInt(posLast) - (posY << log2BlockWidth);
      const UInt blkIdx = (codingParameters.widthInGroups * (posY >> MLS_CG_LOG2_HEIGHT)) + (posX >> MLS_CG_LOG2_WIDTH);
      sigCoeffGroupFlag[blkIdx] = 1;
      numSig--;
    }
  } while (numSig > 0);

  const Int posLastY = posLast >> log2BlockWidth;
  const Int posLastX = posLast - (posLastY << log2BlockWidth);
  codeLastSignificantXY(UInt(posLastX), UInt(posLastY), Int(width), Int(height), compID, codingParameters.scanType);

  const uint16_t baseCgCtx  = static_cast<uint16_t>(chType * NUM_SIG_CG_FLAG_CTX);
  const uint16_t baseSigCtx = static_cast<uint16_t>(getSignificanceMapContextOffset(compID));
  const Int      lastSet    = scanPosLast >> MLS_CG_SIZE;

  UInt c1          = 1;
  UInt goRiceParam = 0;
  Int  scanPosSig  = scanPosLast;

  for (Int subSet = lastSet; subSet >= 0; --subSet)
  {
    Int  numNonZero         = 0;
    const Int subPos        = subSet << MLS_CG_SIZE;
    goRiceParam             = currRiceStat / RExt__GOLOMB_RICE_INCREMENT_DIVISOR;
    bool updateRiceStats    = useRiceAdapt;
    UInt coeffSigns         = 0;
    Int  absCoeff[1 << MLS_CG_SIZE];
    Int  lastNZPosInCG      = -1;
    Int  firstNZPosInCG     = 1 << MLS_CG_SIZE;
    bool escapeInGroup      = false;

    if (scanPosSig == scanPosLast)
    {
      absCoeff[0]    = Int(std::abs(coeff[posLast]));
      coeffSigns     = (coeff[posLast] < 0) ? 1u : 0u;
      numNonZero     = 1;
      lastNZPosInCG  = scanPosSig;
      firstNZPosInCG = scanPosSig;
      scanPosSig--;
    }

    const Int cgBlkPos = Int(codingParameters.scanCG[subSet]);
    const Int cgPosY   = cgBlkPos / Int(codingParameters.widthInGroups);
    const Int cgPosX   = cgBlkPos - (cgPosY * Int(codingParameters.widthInGroups));

    if (subSet == lastSet || subSet == 0)
    {
      sigCoeffGroupFlag[cgBlkPos] = 1;
    }
    else
    {
      const UInt sigCoeffGroup = (sigCoeffGroupFlag[cgBlkPos] != 0) ? 1u : 0u;
      const UInt ctxSig        = getSigCoeffGroupCtxInc(sigCoeffGroupFlag, UInt(cgPosX), UInt(cgPosY),
                                                        codingParameters.widthInGroups, codingParameters.heightInGroups);
      m_binEncoder.encodeBin(sigCoeffGroup, ContextSetCfg::SigCoeffGroup(static_cast<uint16_t>(baseCgCtx + ctxSig)));
    }

    if (sigCoeffGroupFlag[cgBlkPos])
    {
      const Int patternSigCtx = calcPatternSigCtx(sigCoeffGroupFlag, UInt(cgPosX), UInt(cgPosY),
                                                  codingParameters.widthInGroups, codingParameters.heightInGroups);

      for (; scanPosSig >= subPos; --scanPosSig)
      {
        const UInt blkPos = codingParameters.scan[scanPosSig];
        const UInt sig    = (coeff[blkPos] != 0) ? 1u : 0u;
        if (scanPosSig > subPos || subSet == 0 || numNonZero)
        {
          const Int ctxSig = getSigCtxInc(patternSigCtx, codingParameters, scanPosSig,
                                          Int(log2BlockWidth), Int(log2BlockHeight), chType);
          m_binEncoder.encodeBin(sig, ContextSetCfg::SigFlag(static_cast<uint16_t>(baseSigCtx + ctxSig)));
        }
        if (sig)
        {
          absCoeff[numNonZero] = Int(std::abs(coeff[blkPos]));
          coeffSigns           = 2u * coeffSigns + ((coeff[blkPos] < 0) ? 1u : 0u);
          numNonZero++;
          if (lastNZPosInCG == -1)
          {
            lastNZPosInCG = scanPosSig;
          }
          firstNZPosInCG = scanPosSig;
        }
      }
    }
    else
    {
      scanPosSig = subPos - 1;
    }

    if (numNonZero > 0)
    {
      const bool signHidden = (lastNZPosInCG - firstNZPosInCG >= SBH_THRESHOLD);
      const UInt ctxSet     = getContextSetIndex(compID, UInt(subSet), (c1 == 0));
      c1 = 1;

      const uint16_t oneBaseIdx   = static_cast<uint16_t>(NUM_ONE_FLAG_CTX_PER_SET * ctxSet);
      const Int      numC1Flag    = std::min(numNonZero, C1FLAG_NUMBER);
      Int            firstC2Idx   = -1;

      for (Int idx = 0; idx < numC1Flag; ++idx)
      {
        const UInt symbol = (absCoeff[idx] > 1) ? 1u : 0u;
        m_binEncoder.encodeBin(symbol, ContextSetCfg::OneFlag(static_cast<uint16_t>(oneBaseIdx + c1)));
        if (symbol)
        {
          c1 = 0;
          if (firstC2Idx == -1)
          {
            firstC2Idx = idx;
          }
          else
          {
            escapeInGroup = true;
          }
        }
        else if (c1 < 3u && c1 > 0u)
        {
          c1++;
        }
      }

      if (c1 == 0)
      {
        const uint16_t absCtxIdx = static_cast<uint16_t>(NUM_ABS_FLAG_CTX_PER_SET * ctxSet);
        if (firstC2Idx != -1)
        {
          const UInt symbol = (absCoeff[firstC2Idx] > 2) ? 1u : 0u;
          m_binEncoder.encodeBin(symbol, ContextSetCfg::AbsFlag(absCtxIdx));
          if (symbol != 0)
          {
            escapeInGroup = true;
          }
        }
      }

      escapeInGroup = escapeInGroup || (numNonZero > C1FLAG_NUMBER);

      if (escapeInGroup && alignCabacBypass)
      {
        m_binEncoder.align();
      }

      if (beValid && signHidden)
      {
        m_binEncoder.encodeBinsEP(coeffSigns >> 1, numNonZero - 1);
      }
      else
      {
        m_binEncoder.encodeBinsEP(coeffSigns, numNonZero);
      }

      Int firstCoeff2 = 1;
      if (escapeInGroup)
      {
        for (Int idx = 0; idx < numNonZero; ++idx)
        {
          const UInt baseLevel = (idx < C1FLAG_NUMBER) ? UInt(2 + firstCoeff2) : 1u;
          if (UInt(absCoeff[idx]) >= baseLevel)
          {
            const UInt escapeCodeValue = UInt(absCoeff[idx]) - baseLevel;
            xWriteCoefRemainExGolomb(escapeCodeValue, goRiceParam, extendedPrecision, maxLog2TrDynRange);

            if (absCoeff[idx] > (3 << goRiceParam))
            {
              goRiceParam = useRiceAdapt ? (goRiceParam + 1u) : std::min<UInt>(goRiceParam + 1u, 4u);
            }

            if (updateRiceStats)
            {
              const UInt initialRiceParam = currRiceStat / RExt__GOLOMB_RICE_INCREMENT_DIVISOR;
              if (escapeCodeValue >= (3u << initialRiceParam))
              {
                currRiceStat++;
              }
              else if (((escapeCodeValue * 2u) < (1u << initialRiceParam)) && (currRiceStat > 0))
              {
                currRiceStat--;
              }
              updateRiceStats = false;
            }
          }

          if (absCoeff[idx] >= 2)
          {
            firstCoeff2 = 0;
          }
        }
      }
    }
  }
}

void CABACWriter::codeTransformBlock(const CodingUnit& cu,
                                     Position          lumaPos,
                                     ComponentID       comp,
                                     bool              transformSkip,
                                     CCoeffBuf         coeff,
                                     const CodingCfg&  cfg)
{
  if (cfg.useTransformSkip &&
      coeff.width <= (1u << cfg.log2MaxTransformSkipBlockSize))
  {
    m_binEncoder.encodeBin(transformSkip ? 1u : 0u,
                           ContextSetCfg::TransformSkip(static_cast<uint16_t>(toChannelType(comp))));
  }

  const UInt mode = isLuma(comp) ? cu.puAtLuma(lumaPos).lumaIntraMode : cu.resolvedChromaDir();
  TUEntropyCodingParameters params;
  getTUEntropyCodingParameters(params, coeff.width, coeff.height, comp,
                               deriveIntraScanType(coeff.width, comp, mode), false);
  assert(coeff.stride == coeff.width);
  codeCoeffLevels(coeff.buf, coeff.width, coeff.height, comp, cfg, params,
                  (isChroma(comp) ? 2u : 0u) + (transformSkip ? 1u : 0u),
                  cfg.signDataHidingEnabled);
}

void CABACWriter::codeTransformTree(const CodingUnit& cu,
                                    int               nodeIndex,
                                    const CodingCfg&  cfg,
                                    const void*       coeffCtx,
                                    CoeffLookup       lookupCoeff)
{
  struct RqtFrame
  {
    int     nodeIdx;
    uint8_t phase;
  };
  std::array<RqtFrame, 32> stack{};
  size_t                   sp = 0;
  stack[sp++]                 = { nodeIndex, 0u };

  while (sp > 0u)
  {
    const RqtFrame f    = stack[--sp];
    const RQTNode& node = cu.rqt.nodes[static_cast<size_t>(f.nodeIdx)];
    if (f.phase == 0u)
    {
      if (node.splitSignaled)
      {
        codeTransformSubdivFlag(node.isSplit ? 1u : 0u, 5u - (g_aucConvertToBit[node.lumaArea.width] + 2u));
      }

      if (node.lumaArea.width >= 8)
      {
        for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
        {
          if (node.parentIdx < 0 || cu.rqt.effectiveCbf(node.parentIdx, comp))
          {
            m_binEncoder.encodeBin(cu.rqt.effectiveCbf(f.nodeIdx, comp) ? 1u : 0u,
                                   qtCbfCtxId(CHANNEL_TYPE_CHROMA, node.trDepth));
          }
        }
      }

      if (node.isSplit)
      {
        assert(sp + 5u <= stack.size());
        stack[sp++] = { f.nodeIdx, 1u };
        for (int c = 3; c >= 0; --c)
        {
          stack[sp++] = { node.childIdx[static_cast<size_t>(c)], 0u };
        }
        continue;
      }

      m_binEncoder.encodeBin(node.tb[COMPONENT_Y].cbf ? 1u : 0u,
                             qtCbfCtxId(CHANNEL_TYPE_LUMA, node.trDepth == 0 ? 1u : 0u));
    }

    // A split 8x8 owns its two chroma blocks. HM emits them after the fourth luma leaf.
    for (ComponentID comp : { COMPONENT_Y, COMPONENT_Cb, COMPONENT_Cr })
    {
      const auto& slot = node.tb[comp];
      if (!slot.present || !slot.cbf)
      {
        continue;
      }
      codeTransformBlock(cu, node.lumaArea.pos(), comp, slot.transformSkip, lookupCoeff(coeffCtx, node, comp), cfg);
    }
  }
}

void CABACWriter::codeIntraCtuImpl(const PictureCodingStructure& pcs,
                                   UInt                          ctuAddr,
                                   UInt                          sliceStartTsAddr,
                                   UInt                          tileIdx,
                                   bool                          isLastCtuInSegment,
                                   const CodingCfg&              cfg)
{
  auto splitFlag = [&](Position p, UInt depth, bool split)
  {
    const UInt ctx = querySplitFlagContext(pcs, p, depth, sliceStartTsAddr, tileIdx);
    codeSplitFlag(split, ctx);
  };

  pcs.traverseCtuQuadtree(
    ctuAddr,
    [&](const Area& area, uint8_t depth, bool signaled)
    {
      if (signaled)
      {
        splitFlag(area.pos(), depth, true);
      }
    },
    [&](const CodingUnit& cu, bool signaled)
    {
      if (signaled)
      {
        splitFlag(cu.lumaArea.pos(), cu.cuDepth, false);
      }
      if (cu.cuDepth == pcs.log2DiffMaxMinCu())
      {
        m_binEncoder.encodeBin((cu.partSize == SIZE_2Nx2N) ? 1u : 0u, ContextSetCfg::PartSize(0));
      }

      UInt directions[4]{};
      Int  predictors[4][NUM_MOST_PROBABLE_MODES]{};
      for (UInt j = 0; j < cu.numPUs; ++j)
      {
        directions[j] = cu.pus[j].lumaIntraMode;
        std::array<int32_t, 3> mpm{};
        deriveIntraLumaMPM(pcs, cu.pus[j].lumaArea.pos(), sliceStartTsAddr, tileIdx, &cu, mpm);
        std::copy(mpm.begin(), mpm.end(), predictors[j]);
      }
      codeLumaDirections(directions, predictors, cu.numPUs);
      codeChromaPredMode(cu);
      codeTransformTree(cu, 0, cfg, &pcs, &lookupPcsCoeff);
    });

  if (!isLastCtuInSegment)
  {
    codeTerminatingBit(0);
  }
}

void CABACWriter::codeIntraCtu(const Picture& pic, UInt ctuAddr, const Slice& slice)
{
  const UInt sliceStart = slice.sliceCurStartCtuTsAddr;
  const UInt tile       = pic.tileIdxMap[ctuAddr];
  const bool isLast     = (pic.ctuRsToTsAddrMap[ctuAddr] + 1u == slice.sliceSegmentCurEndCtuTsAddr);
  codeIntraCtuImpl(pic.pcs, ctuAddr, sliceStart, tile, isLast, makeCodingCfg(slice));
}

void CABACWriter::codeSubdivAndCbf(const CodingUnit& cu, int nodeIndex, bool includeLuma, bool includeChroma)
{
  const RQTNode& node = cu.rqt.nodes[nodeIndex];
  if (includeLuma && node.splitSignaled)
  {
    codeTransformSubdivFlag(node.isSplit ? 1u : 0u, 5u - (g_aucConvertToBit[node.lumaArea.width] + 2u));
  }

  if (includeChroma && node.lumaArea.width >= 8)
  {
    for (ComponentID comp : { COMPONENT_Cb, COMPONENT_Cr })
    {
      if (node.trDepth == 0 || cu.rqt.effectiveCbf(node.parentIdx, comp))
      {
        m_binEncoder.encodeBin(cu.rqt.effectiveCbf(nodeIndex, comp) ? 1u : 0u,
                               qtCbfCtxId(CHANNEL_TYPE_CHROMA, node.trDepth));
      }
    }
  }

  if (node.isSplit)
  {
    for (auto child : node.childIdx)
    {
      codeSubdivAndCbf(cu, child, includeLuma, includeChroma);
    }
  }
  else if (includeLuma)
  {
    m_binEncoder.encodeBin(node.tb[COMPONENT_Y].cbf ? 1u : 0u,
                           qtCbfCtxId(CHANNEL_TYPE_LUMA, node.trDepth == 0 ? 1u : 0u));
  }
}

void CABACWriter::codeSubtreeCoeffs(const CodingUnit&       cu,
                                    int                     nodeIndex,
                                    ComponentID             comp,
                                    const CodingCfg&        cfg,
                                    const IntraCoeffSource& coeffs)
{
  const RQTNode& node = cu.rqt.nodes[nodeIndex];
  if (node.isSplit)
  {
    for (auto child : node.childIdx)
    {
      codeSubtreeCoeffs(cu, child, comp, cfg, coeffs);
    }
    if (isChroma(comp) && node.tb[comp].present && node.tb[comp].cbf)
    {
      const auto& slot = node.tb[comp];
      codeTransformBlock(cu, node.lumaArea.pos(), comp, slot.transformSkip, lookupCandidateCoeff(&coeffs, node, comp), cfg);
    }
    return;
  }

  const auto& slot = node.tb[comp];
  if (slot.present && slot.cbf)
  {
    codeTransformBlock(cu, node.lumaArea.pos(), comp, slot.transformSkip, lookupCandidateCoeff(&coeffs, node, comp), cfg);
  }
}

UInt CABACWriter::estimateIntraSubtreeBits(const CodingUnit&       cu,
                                           const Slice&            slice,
                                           bool                    includeLuma,
                                           bool                    includeChroma,
                                           bool                    codePartSize,
                                           Int                     singleLumaPuIdx,
                                           const Int               lumaPred[3],
                                           const IntraCoeffSource& coeffs)
{
  EDABK_BENCH_INC_CABAC_EST();
  static_assert(NUM_MOST_PROBABLE_MODES == 3, "Expected 3 MPM candidates in HEVC");
  m_binEncoder.resetBits();

  if (includeLuma)
  {
    if (codePartSize && cu.cuDepth == slice.sps.log2DiffMaxMinCodingBlockSize)
    {
      m_binEncoder.encodeBin((cu.partSize == SIZE_2Nx2N) ? 1u : 0u, ContextSetCfg::PartSize(0));
    }
    if (singleLumaPuIdx >= 0)
    {
      const UInt directions[4]                          = { cu.pus[singleLumaPuIdx].lumaIntraMode, 0, 0, 0 };
      const Int  predictors[4][NUM_MOST_PROBABLE_MODES] = { { lumaPred[0], lumaPred[1], lumaPred[2] } };
      codeLumaDirections(directions, predictors, 1);
    }
  }
  if (includeChroma && codePartSize)
  {
    codeChromaPredMode(cu);
  }

  const CodingCfg cfg = makeCodingCfg(slice);
  codeSubdivAndCbf(cu, 0, includeLuma, includeChroma);
  if (includeLuma)
  {
    codeSubtreeCoeffs(cu, 0, COMPONENT_Y, cfg, coeffs);
  }
  if (includeChroma)
  {
    codeSubtreeCoeffs(cu, 0, COMPONENT_Cb, cfg, coeffs);
    codeSubtreeCoeffs(cu, 0, COMPONENT_Cr, cfg, coeffs);
  }

  return m_binEncoder.getNumWrittenBits();
}

UInt CABACWriter::estimateIntraChromaBlockBits(const CodingUnit& cu,
                                               ComponentID       comp,
                                               bool              cbf,
                                               bool              transformSkip,
                                               CCoeffBuf         coeff,
                                               const Slice&      slice,
                                               UInt              /*zOrderInCtu*/)
{
  EDABK_BENCH_INC_CABAC_EST();
  m_binEncoder.resetBits();
  if (cbf)
  {
    codeTransformBlock(cu, cu.lumaArea.pos(), comp, transformSkip, coeff, makeCodingCfg(slice));
  }
  return m_binEncoder.getNumWrittenBits();
}

void CABACWriter::estimateIntraCuBits(const CodingUnit&       cu,
                                      const Slice&            slice,
                                      const Int               lumaPreds[4][3],
                                      const IntraCoeffSource& coeffs)
{
  EDABK_BENCH_INC_CABAC_EST();
  m_binEncoder.resetBits();

  if (cu.cuDepth == slice.sps.log2DiffMaxMinCodingBlockSize)
  {
    m_binEncoder.encodeBin((cu.partSize == SIZE_2Nx2N) ? 1u : 0u, ContextSetCfg::PartSize(0));
  }

  UInt directions[4]{};
  Int  predictors[4][NUM_MOST_PROBABLE_MODES]{};
  for (UInt j = 0; j < cu.numPUs; ++j)
  {
    directions[j] = cu.pus[j].lumaIntraMode;
    for (UInt i = 0; i < NUM_MOST_PROBABLE_MODES; ++i)
    {
      predictors[j][i] = lumaPreds[j][i];
    }
  }
  codeLumaDirections(directions, predictors, cu.numPUs);
  codeChromaPredMode(cu);
  codeTransformTree(cu, 0, makeCodingCfg(slice), &coeffs, &lookupCandidateCoeff);
}

UInt CABACWriter::estimateLumaModeBits(const BinEncIf& prevBest, UInt mode, const Int mpm[3])
{
  EDABK_BENCH_INC_CABAC_EST();
  static_assert(NUM_MOST_PROBABLE_MODES == 3, "Expected 3 MPM candidates in HEVC");
  m_binEncoder.loadIntraDirMode(prevBest, CHANNEL_TYPE_LUMA);
  m_binEncoder.resetBits();
  const UInt directions[4]                          = { mode, 0, 0, 0 };
  const Int  predictors[4][NUM_MOST_PROBABLE_MODES] = { { mpm[0], mpm[1], mpm[2] } };
  codeLumaDirections(directions, predictors, 1);
  return m_binEncoder.getNumWrittenBits();
}

void CABACWriter::codeSAOSign(UInt code)
{
  m_binEncoder.encodeBinEP(code);
}

void CABACWriter::codeSaoMaxUvlc(UInt code, UInt maxSymbol)
{
  if (maxSymbol == 0)
  {
    return;
  }

  const bool codeLast = (maxSymbol > code);
  if (code == 0)
  {
    m_binEncoder.encodeBinEP(0);
  }
  else
  {
    m_binEncoder.encodeBinEP(1);
    for (UInt i = 0; i < code - 1; ++i)
    {
      m_binEncoder.encodeBinEP(1);
    }
    if (codeLast)
    {
      m_binEncoder.encodeBinEP(0);
    }
  }
}

void CABACWriter::codeSaoUflc(UInt length, UInt code)
{
  m_binEncoder.encodeBinsEP(code, Int(length));
}

void CABACWriter::codeSaoMerge(UInt code)
{
  m_binEncoder.encodeBin((code == 0) ? 0u : 1u, ContextSetCfg::SaoMerge(0));
}

void CABACWriter::codeSaoTypeIdx(UInt code)
{
  if (code == 0)
  {
    m_binEncoder.encodeBin(0u, ContextSetCfg::SaoTypeIdx(0));
  }
  else
  {
    m_binEncoder.encodeBin(1u, ContextSetCfg::SaoTypeIdx(0));
    m_binEncoder.encodeBinEP((code == 1) ? 0u : 1u);
  }
}

void CABACWriter::codeSAOOffsetParam(ComponentID      compIdx,
                                     const SAOOffset& ctbParam,
                                     bool             sliceEnabled,
                                     Int              channelBitDepth)
{
  if (!sliceEnabled)
  {
    assert(ctbParam.modeIdc == SAO_MODE_OFF);
    return;
  }

  const bool isFirstCompOfChType = (getFirstComponentOfChannel(toChannelType(compIdx)) == compIdx);
  if (isFirstCompOfChType)
  {
    UInt symbol = 0;
    if (ctbParam.modeIdc == SAO_MODE_OFF)
    {
      symbol = 0;
    }
    else if (ctbParam.typeIdc == SAO_TYPE_BO)
    {
      symbol = 1;
    }
    else
    {
      assert(ctbParam.typeIdc < SAO_TYPE_START_BO);
      symbol = 2;
    }
    codeSaoTypeIdx(symbol);
  }

  if (ctbParam.modeIdc == SAO_MODE_NEW)
  {
    const Int numClasses = (ctbParam.typeIdc == SAO_TYPE_BO) ? 4 : NUM_SAO_EO_CLASSES;
    Int       offset[4]{};
    Int       k = 0;
    for (Int i = 0; i < numClasses; ++i)
    {
      if (ctbParam.typeIdc != SAO_TYPE_BO && i == SAO_CLASS_EO_PLAIN)
      {
        continue;
      }
      const Int classIdx = (ctbParam.typeIdc == SAO_TYPE_BO)
                             ? ((ctbParam.typeAuxInfo + i) % NUM_SAO_BO_CLASSES)
                             : i;
      offset[k++] = ctbParam.offset[classIdx];
    }

    const Int maxOffsetQVal = SampleAdaptiveOffset::getMaxOffsetQVal(channelBitDepth);
    for (Int i = 0; i < 4; ++i)
    {
      codeSaoMaxUvlc(UInt((offset[i] < 0) ? -offset[i] : offset[i]), UInt(maxOffsetQVal));
    }

    if (ctbParam.typeIdc == SAO_TYPE_BO)
    {
      for (Int i = 0; i < 4; ++i)
      {
        if (offset[i] != 0)
        {
          codeSAOSign((offset[i] < 0) ? 1u : 0u);
        }
      }
      codeSaoUflc(NUM_SAO_BO_CLASSES_LOG2, UInt(ctbParam.typeAuxInfo));
    }
    else if (isFirstCompOfChType)
    {
      assert(ctbParam.typeIdc - SAO_TYPE_START_EO >= 0);
      codeSaoUflc(NUM_SAO_EO_TYPES_LOG2, UInt(ctbParam.typeIdc - SAO_TYPE_START_EO));
    }
  }
}

void CABACWriter::codeSAOBlkParam(SAOBlkParam&     saoBlkParam,
                                  const BitDepths& bitDepths,
                                  const Bool*      sliceEnabled,
                                  bool             leftMergeAvail,
                                  bool             aboveMergeAvail,
                                  bool             onlyEstMergeInfo)
{
  bool isLeftMerge  = false;
  bool isAboveMerge = false;

  if (leftMergeAvail)
  {
    isLeftMerge = (saoBlkParam[COMPONENT_Y].modeIdc == SAO_MODE_MERGE) &&
                  (saoBlkParam[COMPONENT_Y].typeIdc == SAO_MERGE_LEFT);
    codeSaoMerge(isLeftMerge ? 1u : 0u);
  }

  if (aboveMergeAvail && !isLeftMerge)
  {
    isAboveMerge = (saoBlkParam[COMPONENT_Y].modeIdc == SAO_MODE_MERGE) &&
                   (saoBlkParam[COMPONENT_Y].typeIdc == SAO_MERGE_ABOVE);
    codeSaoMerge(isAboveMerge ? 1u : 0u);
  }

  if (onlyEstMergeInfo)
  {
    return;
  }

  if (!isLeftMerge && !isAboveMerge)
  {
    for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
    {
      codeSAOOffsetParam(ComponentID(compIdx), saoBlkParam[compIdx], sliceEnabled[compIdx] != 0,
                         bitDepths.recon[toChannelType(ComponentID(compIdx))]);
    }
  }
}

void CABACWriter::estBit(estBitsSbacStruct* estBitsSbac,
                         Int                width,
                         Int                height,
                         ChannelType        chType,
                         COEFF_SCAN_TYPE    scanType) const
{
  EDABK_BENCH_INC_CABAC_ESTBIT();
  estCBFBit(estBitsSbac);
  estSignificantCoeffGroupMapBit(estBitsSbac, chType);
  estSignificantMapBit(estBitsSbac, width, height, chType);
  estLastSignificantPositionBit(estBitsSbac, width, height, chType, scanType);
  estSignificantCoefficientsBit(estBitsSbac, chType);

  const Ctx& ctx = m_binEncoder.getCtx();
  for (Int i = 0; i < RExt__GOLOMB_RICE_ADAPTATION_STATISTICS_SETS; ++i)
  {
    estBitsSbac->golombRiceAdaptationStatistics[i] = Int(ctx.grAdaptStat(UInt(i)));
  }
}

void CABACWriter::estCBFBit(estBitsSbacStruct* estBitsSbac) const
{
  const Ctx& ctx = m_binEncoder.getCtx();
  for (UInt ctxInc = 0; ctxInc < (NUM_QT_CBF_CTX_SETS * NUM_QT_CBF_CTX_PER_SET); ++ctxInc)
  {
    const BinProbModel& model               = ctx[ContextSetCfg::QtCbf(static_cast<uint16_t>(ctxInc))];
    estBitsSbac->blockCbpBits[ctxInc][0]    = model.getEntropyBits(0);
    estBitsSbac->blockCbpBits[ctxInc][1]    = model.getEntropyBits(1);
  }

  // Matches HM's TEncSbac::estCBFBit stride over QtRootCbf + adjacent context models.
  const BinProbModel* rootCtx = &ctx[ContextSetCfg::QtRootCbf()];
  for (UInt ctxInc = 0; ctxInc < 4; ++ctxInc)
  {
    estBitsSbac->blockRootCbpBits[ctxInc][0] = rootCtx[ctxInc].getEntropyBits(0);
    estBitsSbac->blockRootCbpBits[ctxInc][1] = rootCtx[ctxInc].getEntropyBits(1);
  }
}

void CABACWriter::estSignificantCoeffGroupMapBit(estBitsSbacStruct* estBitsSbac, ChannelType chType) const
{
  const Ctx& ctx = m_binEncoder.getCtx();
  for (Int ctxIdx = 0; ctxIdx < NUM_SIG_CG_FLAG_CTX; ++ctxIdx)
  {
    const BinProbModel& model = ctx[ContextSetCfg::SigCoeffGroup(static_cast<uint16_t>(chType * NUM_SIG_CG_FLAG_CTX + ctxIdx))];
    for (Int bin = 0; bin < 2; ++bin)
    {
      estBitsSbac->significantCoeffGroupBits[ctxIdx][bin] = model.getEntropyBits(bin);
    }
  }
}

void CABACWriter::estSignificantMapBit(estBitsSbacStruct* estBitsSbac, Int width, Int height, ChannelType chType) const
{
  const UInt firstComponent = isLuma(chType) ? COMPONENT_Y : COMPONENT_Cb;
  const UInt lastComponent  = firstComponent;

  Int firstCtx = MAX_INT;
  Int numCtx   = MAX_INT;
  if (width == 4 && height == 4)
  {
    firstCtx = Int(significanceMapContextSetStart[chType][CONTEXT_TYPE_4x4]);
    numCtx   = Int(significanceMapContextSetSize[chType][CONTEXT_TYPE_4x4]);
  }
  else if (width == 8 && height == 8)
  {
    firstCtx = Int(significanceMapContextSetStart[chType][CONTEXT_TYPE_8x8]);
    numCtx   = Int(significanceMapContextSetSize[chType][CONTEXT_TYPE_8x8]);
  }
  else
  {
    firstCtx = Int(significanceMapContextSetStart[chType][CONTEXT_TYPE_NxN]);
    numCtx   = Int(significanceMapContextSetSize[chType][CONTEXT_TYPE_NxN]);
  }

  const Ctx& ctx = m_binEncoder.getCtx();
  for (UInt component = firstComponent; component <= lastComponent; ++component)
  {
    const UInt contextOffset = getSignificanceMapContextOffset(ComponentID(component));

    if (firstCtx > 0)
    {
      const BinProbModel& dcModel = ctx[ContextSetCfg::SigFlag(static_cast<uint16_t>(contextOffset))];
      for (Int bin = 0; bin < 2; ++bin)
      {
        estBitsSbac->significantBits[contextOffset][bin] = dcModel.getEntropyBits(bin);
      }
    }

    const UInt singleIdx = significanceMapContextSetStart[chType][CONTEXT_TYPE_SINGLE];
    const BinProbModel& singleModel = ctx[ContextSetCfg::SigFlag(static_cast<uint16_t>(contextOffset + singleIdx))];
    for (Int bin = 0; bin < 2; ++bin)
    {
      estBitsSbac->significantBits[contextOffset + singleIdx][bin] = singleModel.getEntropyBits(bin);
    }

    for (Int ctxIdx = firstCtx; ctxIdx < firstCtx + numCtx; ++ctxIdx)
    {
      const BinProbModel& model = ctx[ContextSetCfg::SigFlag(static_cast<uint16_t>(contextOffset + UInt(ctxIdx)))];
      for (Int bin = 0; bin < 2; ++bin)
      {
        estBitsSbac->significantBits[contextOffset + UInt(ctxIdx)][bin] = model.getEntropyBits(bin);
      }
    }
  }
}

void CABACWriter::estLastSignificantPositionBit(estBitsSbacStruct* estBitsSbac,
                                                Int                width,
                                                Int                height,
                                                ChannelType        chType,
                                                COEFF_SCAN_TYPE    scanType) const
{
  if (scanType == SCAN_VER)
  {
    std::swap(width, height);
  }

  const UInt firstComponent = isLuma(chType) ? COMPONENT_Y : COMPONENT_Cb;
  const UInt lastComponent  = firstComponent;
  const Ctx& ctx            = m_binEncoder.getCtx();

  for (UInt componentIndex = firstComponent; componentIndex <= lastComponent; ++componentIndex)
  {
    const ComponentID component = ComponentID(componentIndex);
    Int               bitsX     = 0;
    Int               bitsY     = 0;
    Int               blkSizeOffsetX = 0;
    Int               blkSizeOffsetY = 0;
    Int               shiftX         = 0;
    Int               shiftY         = 0;
    getLastSignificantContextParameters(component, width, height, blkSizeOffsetX, blkSizeOffsetY, shiftX, shiftY);

    const ChannelType   channelType  = toChannelType(component);
    const BinProbModel* pCtxX        = &ctx[ContextSetCfg::CtxLastX(static_cast<uint16_t>(channelType * NUM_CTX_LAST_FLAG_XY))];
    const BinProbModel* pCtxY        = &ctx[ContextSetCfg::CtxLastY(static_cast<uint16_t>(channelType * NUM_CTX_LAST_FLAG_XY))];
    Int* const          lastXBitsArr = estBitsSbac->lastXBits[channelType];
    Int* const          lastYBitsArr = estBitsSbac->lastYBits[channelType];

    Int groupIdx = 0;
    for (groupIdx = 0; groupIdx < Int(g_uiGroupIdx[width - 1]); ++groupIdx)
    {
      const Int ctxOffset = blkSizeOffsetX + (groupIdx >> shiftX);
      lastXBitsArr[groupIdx] = bitsX + pCtxX[ctxOffset].getEntropyBits(0);
      bitsX += pCtxX[ctxOffset].getEntropyBits(1);
    }
    lastXBitsArr[groupIdx] = bitsX;

    for (groupIdx = 0; groupIdx < Int(g_uiGroupIdx[height - 1]); ++groupIdx)
    {
      const Int ctxOffset = blkSizeOffsetY + (groupIdx >> shiftY);
      lastYBitsArr[groupIdx] = bitsY + pCtxY[ctxOffset].getEntropyBits(0);
      bitsY += pCtxY[ctxOffset].getEntropyBits(1);
    }
    lastYBitsArr[groupIdx] = bitsY;
  }
}

void CABACWriter::estSignificantCoefficientsBit(estBitsSbacStruct* estBitsSbac, ChannelType chType) const
{
  const Ctx& ctx           = m_binEncoder.getCtx();
  const UInt oneStartIndex = isLuma(chType) ? 0u : NUM_ONE_FLAG_CTX_LUMA;
  const UInt oneStopIndex  = isLuma(chType) ? NUM_ONE_FLAG_CTX_LUMA : NUM_ONE_FLAG_CTX;
  const UInt absStartIndex = isLuma(chType) ? 0u : NUM_ABS_FLAG_CTX_LUMA;
  const UInt absStopIndex  = isLuma(chType) ? NUM_ABS_FLAG_CTX_LUMA : NUM_ABS_FLAG_CTX;

  for (UInt ctxIdx = oneStartIndex; ctxIdx < oneStopIndex; ++ctxIdx)
  {
    const BinProbModel& model              = ctx[ContextSetCfg::OneFlag(static_cast<uint16_t>(ctxIdx))];
    estBitsSbac->m_greaterOneBits[ctxIdx][0] = model.getEntropyBits(0);
    estBitsSbac->m_greaterOneBits[ctxIdx][1] = model.getEntropyBits(1);
  }

  for (UInt ctxIdx = absStartIndex; ctxIdx < absStopIndex; ++ctxIdx)
  {
    const BinProbModel& model            = ctx[ContextSetCfg::AbsFlag(static_cast<uint16_t>(ctxIdx))];
    estBitsSbac->m_levelAbsBits[ctxIdx][0] = model.getEntropyBits(0);
    estBitsSbac->m_levelAbsBits[ctxIdx][1] = model.getEntropyBits(1);
  }
}
