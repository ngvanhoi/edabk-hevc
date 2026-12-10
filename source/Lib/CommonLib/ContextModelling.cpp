#include "ContextModelling.h"
#include "CommonDef.h"
#include "ChromaFormat.h"
#include "ContextTables.h"
#include "Rom.h"

#include <cstdlib>
#include <iostream>

COEFF_SCAN_TYPE deriveIntraScanType(UInt size, ComponentID comp, Int direction)
{
  if (size <= (MDCS_MAXIMUM_WIDTH >> getComponentScaleX(comp, CHROMA_420)) &&
      size <= (MDCS_MAXIMUM_HEIGHT >> getComponentScaleY(comp, CHROMA_420)))
  {
    if (std::abs(direction - VER_IDX) <= MDCS_ANGLE_LIMIT) return SCAN_HOR;
    if (std::abs(direction - HOR_IDX) <= MDCS_ANGLE_LIMIT) return SCAN_VER;
  }
  return SCAN_DIAG;
}

void getTUEntropyCodingParameters(TUEntropyCodingParameters& result, UInt width, UInt height,
                                  ComponentID component, COEFF_SCAN_TYPE scan, Bool singleContext)
{
  const UInt log2BlockWidth  = g_aucConvertToBit[width] + 2;
  const UInt log2BlockHeight = g_aucConvertToBit[height] + 2;
  const ChannelType channelType = toChannelType(component);
  result.scanType = scan;

  result.widthInGroups  = width >> MLS_CG_LOG2_WIDTH;
  result.heightInGroups = height >> MLS_CG_LOG2_HEIGHT;

  const UInt log2WidthInGroups  = g_aucConvertToBit[result.widthInGroups * 4];
  const UInt log2HeightInGroups = g_aucConvertToBit[result.heightInGroups * 4];

  result.scan   = getScanOrder(SCAN_GROUPED_4x4, result.scanType, log2BlockWidth, log2BlockHeight);
  result.scanCG = getScanOrder(SCAN_UNGROUPED, result.scanType, log2WidthInGroups, log2HeightInGroups);

  if (singleContext)
  {
    result.firstSignificanceMapContext = significanceMapContextSetStart[channelType][CONTEXT_TYPE_SINGLE];
  }
  else
  {
    if ((width == 4) && (height == 4))
    {
      result.firstSignificanceMapContext = significanceMapContextSetStart[channelType][CONTEXT_TYPE_4x4];
    }
    else if ((width == 8) && (height == 8))
    {
      result.firstSignificanceMapContext = significanceMapContextSetStart[channelType][CONTEXT_TYPE_8x8];
      if (result.scanType != SCAN_DIAG)
      {
        result.firstSignificanceMapContext += nonDiagonalScan8x8ContextOffset[channelType];
      }
    }
    else
    {
      result.firstSignificanceMapContext = significanceMapContextSetStart[channelType][CONTEXT_TYPE_NxN];
    }
  }
}

Int calcPatternSigCtx(const UInt* sigCoeffGroupFlag, UInt cgPosX, UInt cgPosY,
                      UInt widthInGroups, UInt heightInGroups)
{
  if ((widthInGroups <= 1) && (heightInGroups <= 1))
  {
    return 0;
  }

  const Bool rightAvailable = cgPosX < (widthInGroups - 1);
  const Bool belowAvailable = cgPosY < (heightInGroups - 1);

  UInt sigRight = 0;
  UInt sigLower = 0;

  if (rightAvailable)
  {
    sigRight = ((sigCoeffGroupFlag[(cgPosY * widthInGroups) + cgPosX + 1] != 0) ? 1 : 0);
  }
  if (belowAvailable)
  {
    sigLower = ((sigCoeffGroupFlag[(cgPosY + 1) * widthInGroups + cgPosX] != 0) ? 1 : 0);
  }

  return sigRight + (sigLower << 1);
}

Int getSigCtxInc(Int patternSigCtx, const TUEntropyCodingParameters& codingParameters,
                 Int scanPosition, Int log2BlockWidth, Int log2BlockHeight,
                 ChannelType chanType)
{
  if (codingParameters.firstSignificanceMapContext == significanceMapContextSetStart[chanType][CONTEXT_TYPE_SINGLE])
  {
    return significanceMapContextSetStart[chanType][CONTEXT_TYPE_SINGLE];
  }

  const UInt rasterPosition = codingParameters.scan[scanPosition];
  const UInt posY           = rasterPosition >> log2BlockWidth;
  const UInt posX           = rasterPosition - (posY << log2BlockWidth);

  if ((posX + posY) == 0)
  {
    return 0;
  }

  Int offset = MAX_INT;

  if ((log2BlockWidth == 2) && (log2BlockHeight == 2))
  {
    offset = ctxIndMap4x4[(4 * posY) + posX];
  }
  else
  {
    Int cnt = 0;

    switch (patternSigCtx)
    {
      case 0:
      {
        const Int posXinSubset     = posX & ((1 << MLS_CG_LOG2_WIDTH) - 1);
        const Int posYinSubset     = posY & ((1 << MLS_CG_LOG2_HEIGHT) - 1);
        const Int posTotalInSubset = posXinSubset + posYinSubset;

        const UInt context1Threshold = NEIGHBOURHOOD_00_CONTEXT_1_THRESHOLD_4x4;
        const UInt context2Threshold = NEIGHBOURHOOD_00_CONTEXT_2_THRESHOLD_4x4;

        cnt = (posTotalInSubset >= Int(context1Threshold)) ? 0 : ((posTotalInSubset >= Int(context2Threshold)) ? 1 : 2);
      }
      break;

      case 1:
      {
        const Int posYinSubset = posY & ((1 << MLS_CG_LOG2_HEIGHT) - 1);
        const Int groupHeight  = 1 << MLS_CG_LOG2_HEIGHT;

        cnt = (posYinSubset >= (groupHeight >> 1)) ? 0 : ((posYinSubset >= (groupHeight >> 2)) ? 1 : 2);
      }
      break;

      case 2:
      {
        const Int posXinSubset = posX & ((1 << MLS_CG_LOG2_WIDTH) - 1);
        const Int groupWidth   = 1 << MLS_CG_LOG2_WIDTH;

        cnt = (posXinSubset >= (groupWidth >> 1)) ? 0 : ((posXinSubset >= (groupWidth >> 2)) ? 1 : 2);
      }
      break;

      case 3:
        cnt = 2;
        break;

      default:
        std::cerr << "ERROR: Invalid patternSigCtx \"" << patternSigCtx << "\" in getSigCtxInc" << std::endl;
        std::exit(1);
    }

    const Bool notFirstGroup = ((posX >> MLS_CG_LOG2_WIDTH) + (posY >> MLS_CG_LOG2_HEIGHT)) > 0;
    offset = (notFirstGroup ? notFirstGroupNeighbourhoodContextOffset[chanType] : 0) + cnt;
  }

  return codingParameters.firstSignificanceMapContext + offset;
}

UInt getSigCoeffGroupCtxInc(const UInt* sigCoeffGroupFlag, UInt cgPosX, UInt cgPosY,
                            UInt widthInGroups, UInt heightInGroups)
{
  UInt sigRight = 0;
  UInt sigLower = 0;

  if (cgPosX < (widthInGroups - 1))
  {
    sigRight = ((sigCoeffGroupFlag[(cgPosY * widthInGroups) + cgPosX + 1] != 0) ? 1 : 0);
  }
  if (cgPosY < (heightInGroups - 1))
  {
    sigLower = ((sigCoeffGroupFlag[(cgPosY + 1) * widthInGroups + cgPosX] != 0) ? 1 : 0);
  }

  return ((sigRight + sigLower) != 0) ? 1 : 0;
}
