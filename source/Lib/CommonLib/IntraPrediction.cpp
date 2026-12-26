/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 *
 * Copyright (c) 2010-2026, ITU/ISO/IEC
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *  * Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *  * Neither the name of the ITU/ISO/IEC nor the names of its contributors may
 *    be used to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "IntraPrediction.h"
#include "ChromaFormat.h"
#include "Rom.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>

namespace
{
constexpr UChar kIntraFilterThresholds[MAX_NUM_CHANNEL_TYPE][5] =
{
  {10, 7, 1, 0, 10}, // Luma: 4x4, 8x8, 16x16, 32x32, 64x64
  {10, 7, 1, 0, 10}  // Chroma: 4xn, 8xn, 16xn, 32xn, 64xn
};
}

void prepareIntraReferences(CPelBuf rec, Position origin, Size unit, const Bool* available,
                            Int bitDepth, Int bitDepthDelta, PelBuf ref)
{
  const Int left = ref.height - 1;
  const Int top = ref.width - 1;
  const Int leftUnits = left / unit.height;
  Pel line[4 * MAX_CU_SIZE + 1];
  assert(left + top + 1 <= Int(sizeof(line) / sizeof(*line)));
  bool haveSample = false;
  Pel previous = Pel(1 << (bitDepth - 1));
  // HEVC substitutes the first available sample backwards, then propagates
  // the preceding sample across every subsequent unavailable interval.
  for (Int i = 0; i <= left + top; ++i)
  {
    const Int index = i < left ? i / Int(unit.height) :
                      i == left ? leftUnits : leftUnits + 1 + (i - left - 1) / Int(unit.width);
    if (available[index])
    {
      const Int x = i <= left ? origin.x - 1 : origin.x + i - left - 1;
      const Int y = i < left ? origin.y + left - i - 1 : origin.y - 1;
      previous = Pel(rec.at(x, y) << bitDepthDelta);
      if (!haveSample)
      {
        std::fill_n(line, i, previous);
        haveSample = true;
      }
    }
    line[i] = previous;
  }
  for (Int y = 1; y <= left; ++y) ref.at(0, y) = line[left - y];
  std::copy_n(line + left, top + 1, ref.row(0));
}

void filterIntraReferences(CPelBuf src, PelBuf dst, Int bitDepth, bool strong)
{
  assert(src == dst);
  const UInt right = src.width - 1, bottom = src.height - 1;
  const Pel tl = src.at(0, 0), bl = src.at(0, bottom), tr = src.at(right, 0);
  const Int threshold = 1 << (bitDepth - 5);
  strong = strong && right >= 64 &&
           std::abs(bl + tl - 2 * src.at(0, bottom / 2)) < threshold &&
           std::abs(tl + tr - 2 * src.at(right / 2, 0)) < threshold;
  dst.at(0, bottom) = bl;
  dst.at(right, 0) = tr;
  dst.at(0, 0) = strong ? tl : (src.at(0, 1) + 2 * tl + src.at(1, 0) + 2) >> 2;
  for (UInt y = 1; y < bottom; ++y)
    dst.at(0, y) = strong ? ((bottom-y)*tl + y*bl + bottom/2) / bottom :
                            (src.at(0,y-1) + 2*src.at(0,y) + src.at(0,y+1) + 2) >> 2;
  for (UInt x = 1; x < right; ++x)
    dst.at(x, 0) = strong ? ((right-x)*tl + x*tr + right/2) / right :
                            (src.at(x-1,0) + 2*src.at(x,0) + src.at(x+1,0) + 2) >> 2;
}

namespace
{
void angular(CPelBuf ref, PelBuf dst, Int bitDepth, ChannelType channelType, UInt dirMode, bool bEnableEdgeFilters)
{
  Pel* pTrueDst = dst.buf;
  const auto dstStrideTrue = dst.stride;
  Int width = dst.width;
  Int height = dst.height;

  // Map the mode index to main prediction direction and angle
  assert(dirMode > DC_IDX && dirMode < NUM_INTRA_MODE - 1);
  const Bool       bIsModeVer         = (dirMode >= 18);
  const Int        intraPredAngleMode = (bIsModeVer) ? (Int)dirMode - VER_IDX :  -((Int)dirMode - HOR_IDX);
  const Int        absAngMode         = abs(intraPredAngleMode);
  const Int        signAng            = intraPredAngleMode < 0 ? -1 : 1;
  const Bool       edgeFilter         = bEnableEdgeFilters && isLuma(channelType) && (width <= MAXIMUM_INTRA_FILTERED_WIDTH) && (height <= MAXIMUM_INTRA_FILTERED_HEIGHT);

  // Set bitshifts and scale the angle parameter to block size
  static const Int angTable[9]    = {0,    2,    5,   9,  13,  17,  21,  26,  32};
  static const Int invAngTable[9] = {0, 4096, 1638, 910, 630, 482, 390, 315, 256}; // (256 * 32) / Angle
  Int invAngle                    = invAngTable[absAngMode];
  Int absAng                      = angTable[absAngMode];
  Int intraPredAngle              = signAng * absAng;

  Pel* refMain;
  Pel* refSide;

  Pel  refAbove[2*MAX_CU_SIZE+1];
  Pel  refLeft[2*MAX_CU_SIZE+1];

  // Initialize the Main and Left reference array.
  if (intraPredAngle < 0)
  {
    const Int refMainOffsetPreScale = (bIsModeVer ? height : width ) - 1;
    const Int refMainOffset         = height - 1;
    for (Int x=0;x<width+1;x++)
    {
      refAbove[x+refMainOffset] = ref.at(x, 0);
    }
    for (Int y=0;y<height+1;y++)
    {
      refLeft[y+refMainOffset] = ref.at(0, y);
    }
    refMain = (bIsModeVer ? refAbove : refLeft)  + refMainOffset;
    refSide = (bIsModeVer ? refLeft  : refAbove) + refMainOffset;

    // Extend the Main reference to the left.
    Int invAngleSum    = 128;       // rounding for (shift by 8)
    for (Int k=-1; k>(refMainOffsetPreScale+1)*intraPredAngle>>5; k--)
    {
      invAngleSum += invAngle;
      refMain[k] = refSide[invAngleSum>>8];
    }
  }
  else
  {
    for (Int x=0;x<2*width+1;x++)
    {
      refAbove[x] = ref.at(x, 0);
    }
    for (Int y=0;y<2*height+1;y++)
    {
      refLeft[y] = ref.at(0, y);
    }
    refMain = bIsModeVer ? refAbove : refLeft ;
    refSide = bIsModeVer ? refLeft  : refAbove;
  }

  // swap width/height if we are doing a horizontal mode:
  Pel tempArray[MAX_CU_SIZE*MAX_CU_SIZE];
  const Int dstStride = bIsModeVer ? dstStrideTrue : MAX_CU_SIZE;
  Pel *pDst = bIsModeVer ? pTrueDst : tempArray;
  if (!bIsModeVer)
  {
    std::swap(width, height);
  }

  if (intraPredAngle == 0)  // pure vertical or pure horizontal
  {
    for (Int y=0;y<height;y++)
    {
      for (Int x=0;x<width;x++)
      {
        pDst[y*dstStride+x] = refMain[x+1];
      }
    }

    if (edgeFilter)
    {
      for (Int y=0;y<height;y++)
      {
        pDst[y*dstStride] = Clip3 (0, ((1 << bitDepth) - 1), pDst[y*dstStride] + (( refSide[y+1] - refSide[0] ) >> 1) );
      }
    }
  }
  else
  {
    Pel *pDsty=pDst;

    for (Int y=0, deltaPos=intraPredAngle; y<height; y++, deltaPos+=intraPredAngle, pDsty+=dstStride)
    {
      const Int deltaInt   = deltaPos >> 5;
      const Int deltaFract = deltaPos & (32 - 1);

      if (deltaFract)
      {
        // Do linear filtering
        const Pel *pRM = refMain + (deltaInt + 1);
        Int lastRefMainPel=*pRM++;
        for (Int x=0;x<width;pRM++,x++)
        {
          Int thisRefMainPel=*pRM;
          pDsty[x+0] = (Pel) ( ((32-deltaFract)*lastRefMainPel + deltaFract*thisRefMainPel +16) >> 5 );
          lastRefMainPel=thisRefMainPel;
        }
      }
      else
      {
        // Just copy the integer samples
        for (Int x=0;x<width; x++)
        {
          pDsty[x] = refMain[x+deltaInt+1];
        }
      }
    }
  }

  // Flip the block if this is the horizontal mode
  if (!bIsModeVer)
  {
    for (Int y=0; y<height; y++)
    {
      for (Int x=0; x<width; x++)
      {
        pTrueDst[x*dstStrideTrue] = pDst[x];
      }
      pTrueDst++;
      pDst+=dstStride;
    }
  }
}

void planar(CPelBuf ref, PelBuf dst)
{
  const UInt width = dst.width, height = dst.height;
  assert(width <= height);

  Int leftColumn[MAX_CU_SIZE+1] = {0};
  Int topRow[MAX_CU_SIZE+1] = {0};
  Int bottomRow[MAX_CU_SIZE] = {0};
  Int rightColumn[MAX_CU_SIZE] = {0};
  UInt shift1Dhor = g_aucConvertToBit[ width ] + 2;
  UInt shift1Dver = g_aucConvertToBit[ height ] + 2;

  // Get left and above reference column and row
  for(Int k=0;k<width+1;k++)
  {
    topRow[k] = ref.at(k+1, 0);
  }

  for (Int k=0; k < height+1; k++)
  {
    leftColumn[k] = ref.at(0, k+1);
  }

  // Prepare intermediate variables used in interpolation
  Int bottomLeft = leftColumn[height];
  Int topRight   = topRow[width];

  for(Int k=0;k<width;k++)
  {
    bottomRow[k]  = bottomLeft - topRow[k];
    topRow[k]     <<= shift1Dver;
  }

  for(Int k=0;k<height;k++)
  {
    rightColumn[k]  = topRight - leftColumn[k];
    leftColumn[k]   <<= shift1Dhor;
  }

  const UInt topRowShift = 0;

  // Generate prediction signal
  for (Int y=0;y<height;y++)
  {
    Int horPred = leftColumn[y] + width;
    for (Int x=0;x<width;x++)
    {
      horPred += rightColumn[y];
      topRow[x] += bottomRow[x];

      Int vertPred = ((topRow[x] + topRowShift)>>topRowShift);
      dst.at(x,y) = ( horPred + vertPred ) >> (shift1Dhor+1);
    }
  }
}

}

Pel intraDcValue(CPelBuf ref, Size block)
{
  const UInt width = block.width, height = block.height;
  Int sum = 0;
  for (UInt x = 0; x < width; ++x) sum += ref.at(x + 1, 0);
  for (UInt y = 0; y < height; ++y) sum += ref.at(0, y + 1);
  return (sum + width) / (width + height);
}

void predictIntra(CPelBuf ref, PelBuf dst, UInt mode, ChannelType channel, Int bitDepth, bool edgeFilter)
{
  assert(ref.width == 2 * dst.width + 1 && ref.height == 2 * dst.height + 1);
  if (mode == PLANAR_IDX) return planar(ref, dst);
  if (mode != DC_IDX) return angular(ref, dst, bitDepth, channel, mode, edgeFilter);
  const Pel dc = intraDcValue(ref, dst);
  for (UInt y = 0; y < dst.height; ++y) std::fill_n(dst.row(y), dst.width, dc);
  if (isLuma(channel) && dst.width <= MAXIMUM_INTRA_FILTERED_WIDTH && dst.height <= MAXIMUM_INTRA_FILTERED_HEIGHT)
  {
    dst.at(0,0) = (ref.at(1,0) + ref.at(0,1) + 2*dc + 2) >> 2;
    for (UInt x = 1; x < dst.width; ++x) dst.at(x,0) = (ref.at(x+1,0) + 3*dc + 2) >> 2;
    for (UInt y = 1; y < dst.height; ++y) dst.at(0,y) = (ref.at(0,y+1) + 3*dc + 2) >> 2;
  }
}

bool shouldFilterIntraReferences(ComponentID comp, UInt mode, UInt width, UInt height,
                                 ChromaFormat chromaFormat, bool smoothingDisabled)
{
  const ChannelType chType = toChannelType(comp);
  if (!filterIntraReferenceSamples(chType, chromaFormat, smoothingDisabled))
  {
    return false;
  }

  assert(width >= 4 && height >= 4 && width < 128 && height < 128);
  (void)height;
  if (mode == DC_IDX)
  {
    return false;
  }

  const Int diff = std::min<Int>(std::abs(Int(mode) - HOR_IDX), std::abs(Int(mode) - VER_IDX));
  const UInt sizeIndex = g_aucConvertToBit[width];
  assert(sizeIndex < 5);
  return diff > kIntraFilterThresholds[chType][sizeIndex];
}
