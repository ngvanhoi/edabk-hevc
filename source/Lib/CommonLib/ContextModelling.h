#pragma once

#include "CommonDef.h"

COEFF_SCAN_TYPE deriveIntraScanType(UInt size, ComponentID comp, Int direction);

void getTUEntropyCodingParameters(TUEntropyCodingParameters& result, UInt width, UInt height,
                                  ComponentID component, COEFF_SCAN_TYPE scan, Bool singleContext);

Int calcPatternSigCtx(const UInt* sigCoeffGroupFlag, UInt cgPosX, UInt cgPosY,
                      UInt widthInGroups, UInt heightInGroups);

Int getSigCtxInc(Int patternSigCtx, const TUEntropyCodingParameters& codingParameters,
                 Int scanPosition, Int log2BlockWidth, Int log2BlockHeight,
                 ChannelType chanType);

UInt getSigCoeffGroupCtxInc(const UInt* sigCoeffGroupFlag, UInt cgPosX, UInt cgPosY,
                            UInt widthInGroups, UInt heightInGroups);
