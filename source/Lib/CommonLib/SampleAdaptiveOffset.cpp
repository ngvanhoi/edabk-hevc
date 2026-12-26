/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "SampleAdaptiveOffset.h"

#include "ChromaFormat.h"
#include "Picture.h"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace
{

inline Int saoSgn(Int val)
{
  return (0 < val) - (val < 0);
}

} // namespace

void SaoPaddedPlane::allocate(UInt w, UInt h)
{
  width  = w;
  height = h;
  stride = w + 2u * Margin;
  data.assign(static_cast<size_t>(stride) * static_cast<size_t>(h + 2u * Margin), Pel(0));
}

void SaoPaddedPlane::release()
{
  width  = 0;
  height = 0;
  stride = 0;
  data.clear();
  data.shrink_to_fit();
}

void SaoPaddedPlane::copyAndExtendBorder(CPelBuf src)
{
  assert(src.width == width && src.height == height);
  if (width == 0 || height == 0)
  {
    return;
  }

  Pel* dstOrigin = data.data() + static_cast<ptrdiff_t>(Margin) * static_cast<ptrdiff_t>(stride) +
                   static_cast<ptrdiff_t>(Margin);
  for (UInt y = 0; y < height; ++y)
  {
    Pel*       dstRow = dstOrigin + static_cast<ptrdiff_t>(y) * static_cast<ptrdiff_t>(stride);
    const Pel* srcRow = src.row(y);
    if (srcRow != dstRow)
    {
      std::memcpy(dstRow, srcRow, sizeof(Pel) * static_cast<size_t>(width));
    }
    for (UInt x = 0; x < Margin; ++x)
    {
      dstRow[-static_cast<ptrdiff_t>(Margin) + static_cast<ptrdiff_t>(x)] = dstRow[0];
      dstRow[width + x]                                                   = dstRow[width - 1];
    }
  }

  Pel* bottomRow = dstOrigin + static_cast<ptrdiff_t>(height - 1u) * static_cast<ptrdiff_t>(stride) -
                   static_cast<ptrdiff_t>(Margin);
  for (UInt y = 0; y < Margin; ++y)
  {
    std::memcpy(bottomRow + static_cast<ptrdiff_t>(y + 1u) * static_cast<ptrdiff_t>(stride),
                bottomRow,
                sizeof(Pel) * static_cast<size_t>(stride));
  }

  Pel* topRow = dstOrigin - static_cast<ptrdiff_t>(Margin);
  for (UInt y = 0; y < Margin; ++y)
  {
    std::memcpy(topRow - static_cast<ptrdiff_t>(y + 1u) * static_cast<ptrdiff_t>(stride),
                topRow,
                sizeof(Pel) * static_cast<size_t>(stride));
  }
}

PelBuf SaoPaddedPlane::view()
{
  Pel* origin = data.empty()
                  ? nullptr
                  : (data.data() + static_cast<ptrdiff_t>(Margin) * static_cast<ptrdiff_t>(stride) +
                     static_cast<ptrdiff_t>(Margin));
  return PelBuf(origin, static_cast<ptrdiff_t>(stride), width, height);
}

CPelBuf SaoPaddedPlane::view() const
{
  const Pel* origin = data.empty()
                        ? nullptr
                        : (data.data() + static_cast<ptrdiff_t>(Margin) * static_cast<ptrdiff_t>(stride) +
                           static_cast<ptrdiff_t>(Margin));
  return CPelBuf(origin, static_cast<ptrdiff_t>(stride), width, height);
}

void SampleAdaptiveOffset::create(Int          picWidth,
                                  Int          picHeight,
                                  ChromaFormat format,
                                  UInt         maxCUWidth,
                                  UInt         maxCUHeight,
                                  UInt         lumaBitShift,
                                  UInt         chromaBitShift)
{
  destroy();

  m_picWidth        = picWidth;
  m_picHeight       = picHeight;
  m_chromaFormatIDC = format;
  m_maxCUWidth      = static_cast<Int>(maxCUWidth);
  m_maxCUHeight     = static_cast<Int>(maxCUHeight);

  m_numCTUInWidth  = (m_picWidth / m_maxCUWidth) + ((m_picWidth % m_maxCUWidth) ? 1 : 0);
  m_numCTUInHeight = (m_picHeight / m_maxCUHeight) + ((m_picHeight % m_maxCUHeight) ? 1 : 0);
  m_numCTUsPic     = m_numCTUInHeight * m_numCTUInWidth;

  const UInt numComp = getNumberValidComponents(m_chromaFormatIDC);
  for (UInt compIdx = 0; compIdx < numComp; ++compIdx)
  {
    const ComponentID comp = ComponentID(compIdx);
    const UInt        csx  = getComponentScaleX(comp, m_chromaFormatIDC);
    const UInt        csy  = getComponentScaleY(comp, m_chromaFormatIDC);
    m_tempPlanes[compIdx].allocate(static_cast<UInt>(m_picWidth) >> csx,
                                   static_cast<UInt>(m_picHeight) >> csy);
  }

  for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
  {
    m_offsetStepLog2[compIdx] = isLuma(ComponentID(compIdx)) ? lumaBitShift : chromaBitShift;
  }

  m_signLineBuf1.assign(static_cast<size_t>(m_maxCUWidth + 2), 0);
  m_signLineBuf2.assign(static_cast<size_t>(m_maxCUWidth + 2), 0);
}

void SampleAdaptiveOffset::destroy()
{
  for (SaoPaddedPlane& plane : m_tempPlanes)
  {
    plane.release();
  }
  m_signLineBuf1.clear();
  m_signLineBuf2.clear();
}

void SampleAdaptiveOffset::invertQuantOffsets(ComponentID compIdx,
                                              Int         typeIdc,
                                              Int         typeAuxInfo,
                                              Int*        dstOffsets,
                                              const Int*  srcOffsets) const
{
  Int codedOffset[MAX_NUM_SAO_CLASSES];
  std::memcpy(codedOffset, srcOffsets, sizeof(Int) * MAX_NUM_SAO_CLASSES);
  std::memset(dstOffsets, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);

  if (typeIdc == SAO_TYPE_START_BO)
  {
    for (Int i = 0; i < 4; ++i)
    {
      const Int band  = (typeAuxInfo + i) % NUM_SAO_BO_CLASSES;
      dstOffsets[band] = codedOffset[band] * (1 << m_offsetStepLog2[compIdx]);
    }
  }
  else
  {
    for (Int i = 0; i < NUM_SAO_EO_CLASSES; ++i)
    {
      dstOffsets[i] = codedOffset[i] * (1 << m_offsetStepLog2[compIdx]);
    }
    assert(dstOffsets[SAO_CLASS_EO_PLAIN] == 0);
  }
}

void SampleAdaptiveOffset::reconstructBlkSAOParam(SAOBlkParam& recParam,
                                                  SAOBlkParam* mergeList[NUM_SAO_MERGE_TYPES]) const
{
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
  {
    const ComponentID component   = ComponentID(compIdx);
    SAOOffset&        offsetParam = recParam[component];

    if (offsetParam.modeIdc == SAO_MODE_OFF)
    {
      continue;
    }

    switch (offsetParam.modeIdc)
    {
    case SAO_MODE_NEW:
      invertQuantOffsets(component, offsetParam.typeIdc, offsetParam.typeAuxInfo, offsetParam.offset, offsetParam.offset);
      break;
    case SAO_MODE_MERGE:
    {
      SAOBlkParam* mergeTarget = mergeList[offsetParam.typeIdc];
      assert(mergeTarget != nullptr);
      offsetParam = (*mergeTarget)[component];
      break;
    }
    default:
      assert(false && "Unsupported SAO mode");
      break;
    }
  }
}

Int SampleAdaptiveOffset::getMergeList(const Picture& pic,
                                       Int            ctuRsAddr,
                                       SAOBlkParam*   blkParams,
                                       SAOBlkParam*   mergeList[NUM_SAO_MERGE_TYPES]) const
{
  const Int ctuX                  = ctuRsAddr % m_numCTUInWidth;
  const Int ctuY                  = ctuRsAddr / m_numCTUInWidth;
  Int       numValidMergeCandidates = 0;

  for (Int mergeType = 0; mergeType < NUM_SAO_MERGE_TYPES; ++mergeType)
  {
    SAOBlkParam* mergeCandidate = nullptr;
    switch (mergeType)
    {
    case SAO_MERGE_ABOVE:
      if (ctuY > 0)
      {
        const Int mergedCTUPos = ctuRsAddr - m_numCTUInWidth;
        if (pic.getSAOMergeAvailability(ctuRsAddr, mergedCTUPos))
        {
          mergeCandidate = &blkParams[mergedCTUPos];
        }
      }
      break;
    case SAO_MERGE_LEFT:
      if (ctuX > 0)
      {
        const Int mergedCTUPos = ctuRsAddr - 1;
        if (pic.getSAOMergeAvailability(ctuRsAddr, mergedCTUPos))
        {
          mergeCandidate = &blkParams[mergedCTUPos];
        }
      }
      break;
    default:
      assert(false && "Unsupported SAO merge type");
      break;
    }

    mergeList[mergeType] = mergeCandidate;
    if (mergeCandidate != nullptr)
    {
      ++numValidMergeCandidates;
    }
  }

  return numValidMergeCandidates;
}

void SampleAdaptiveOffset::offsetBlock(Int                     channelBitDepth,
                                       Int                     typeIdx,
                                       const Int*              offset,
                                       CPelBuf                 src,
                                       PelBuf                  res,
                                       const SaoBoundaryAvail& avail)
{
  const Int width  = static_cast<Int>(src.width);
  const Int height = static_cast<Int>(src.height);
  if (width <= 0 || height <= 0)
  {
    return;
  }

  if (static_cast<Int>(m_signLineBuf1.size()) < std::max(width, m_maxCUWidth) + 2)
  {
    const size_t bufLen = static_cast<size_t>(std::max(width, m_maxCUWidth) + 2);
    m_signLineBuf1.assign(bufLen, 0);
    m_signLineBuf2.assign(bufLen, 0);
  }

  const Int       maxSampleValueIncl = (1 << channelBitDepth) - 1;
  const ptrdiff_t srcStride          = src.stride;
  const ptrdiff_t resStride          = res.stride;
  const Pel*      srcLine            = src.buf;
  Pel*            resLine            = res.buf;

  switch (typeIdx)
  {
  case SAO_TYPE_EO_0:
  {
    const Int* eoOffset = offset + 2;
    const Int  startX   = avail.left ? 0 : 1;
    const Int  endX     = avail.right ? width : (width - 1);
    for (Int y = 0; y < height; ++y)
    {
      SChar signLeft = static_cast<SChar>(saoSgn(srcLine[startX] - srcLine[startX - 1]));
      for (Int x = startX; x < endX; ++x)
      {
        const SChar signRight = static_cast<SChar>(saoSgn(srcLine[x] - srcLine[x + 1]));
        const Int   edgeType  = signRight + signLeft;
        signLeft              = static_cast<SChar>(-signRight);
        resLine[x]            = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
      }
      srcLine += srcStride;
      resLine += resStride;
    }
    break;
  }
  case SAO_TYPE_EO_90:
  {
    const Int* eoOffset   = offset + 2;
    SChar*     signUpLine = m_signLineBuf1.data();
    const Int  startY     = avail.above ? 0 : 1;
    const Int  endY       = avail.below ? height : (height - 1);
    if (!avail.above)
    {
      srcLine += srcStride;
      resLine += resStride;
    }

    const Pel* srcLineAbove = srcLine - srcStride;
    for (Int x = 0; x < width; ++x)
    {
      signUpLine[x] = static_cast<SChar>(saoSgn(srcLine[x] - srcLineAbove[x]));
    }

    for (Int y = startY; y < endY; ++y)
    {
      const Pel* srcLineBelow = srcLine + srcStride;
      for (Int x = 0; x < width; ++x)
      {
        const SChar signDown = static_cast<SChar>(saoSgn(srcLine[x] - srcLineBelow[x]));
        const Int   edgeType = signDown + signUpLine[x];
        signUpLine[x]        = static_cast<SChar>(-signDown);
        resLine[x]           = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
      }
      srcLine += srcStride;
      resLine += resStride;
    }
    break;
  }
  case SAO_TYPE_EO_135:
  {
    const Int* eoOffset     = offset + 2;
    SChar*     signUpLine   = m_signLineBuf1.data();
    SChar*     signDownLine = m_signLineBuf2.data();
    const Int  startX       = avail.left ? 0 : 1;
    const Int  endX         = avail.right ? width : (width - 1);

    const Pel* srcLineBelow = srcLine + srcStride;
    for (Int x = startX; x < endX + 1; ++x)
    {
      signUpLine[x] = static_cast<SChar>(saoSgn(srcLineBelow[x] - srcLine[x - 1]));
    }

    const Pel* srcLineAbove    = srcLine - srcStride;
    const Int  firstLineStartX = avail.aboveLeft ? 0 : 1;
    const Int  firstLineEndX   = avail.above ? endX : 1;
    for (Int x = firstLineStartX; x < firstLineEndX; ++x)
    {
      const Int edgeType = saoSgn(srcLine[x] - srcLineAbove[x - 1]) - signUpLine[x + 1];
      resLine[x]         = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
    }
    srcLine += srcStride;
    resLine += resStride;

    for (Int y = 1; y < height - 1; ++y)
    {
      srcLineBelow = srcLine + srcStride;
      for (Int x = startX; x < endX; ++x)
      {
        const SChar signDown  = static_cast<SChar>(saoSgn(srcLine[x] - srcLineBelow[x + 1]));
        const Int   edgeType  = signDown + signUpLine[x];
        resLine[x]            = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
        signDownLine[x + 1]   = static_cast<SChar>(-signDown);
      }
      signDownLine[startX] = static_cast<SChar>(saoSgn(srcLineBelow[startX] - srcLine[startX - 1]));

      std::swap(signUpLine, signDownLine);
      srcLine += srcStride;
      resLine += resStride;
    }

    srcLineBelow              = srcLine + srcStride;
    const Int lastLineStartX  = avail.below ? startX : (width - 1);
    const Int lastLineEndX    = avail.belowRight ? width : (width - 1);
    for (Int x = lastLineStartX; x < lastLineEndX; ++x)
    {
      const Int edgeType = saoSgn(srcLine[x] - srcLineBelow[x + 1]) + signUpLine[x];
      resLine[x]         = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
    }
    break;
  }
  case SAO_TYPE_EO_45:
  {
    const Int* eoOffset   = offset + 2;
    SChar*     signUpLine = m_signLineBuf1.data() + 1;
    const Int  startX     = avail.left ? 0 : 1;
    const Int  endX       = avail.right ? width : (width - 1);

    const Pel* srcLineBelow = srcLine + srcStride;
    for (Int x = startX - 1; x < endX; ++x)
    {
      signUpLine[x] = static_cast<SChar>(saoSgn(srcLineBelow[x] - srcLine[x + 1]));
    }

    const Pel* srcLineAbove    = srcLine - srcStride;
    const Int  firstLineStartX = avail.above ? startX : (width - 1);
    const Int  firstLineEndX   = avail.aboveRight ? width : (width - 1);
    for (Int x = firstLineStartX; x < firstLineEndX; ++x)
    {
      const Int edgeType = saoSgn(srcLine[x] - srcLineAbove[x + 1]) - signUpLine[x - 1];
      resLine[x]         = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
    }
    srcLine += srcStride;
    resLine += resStride;

    for (Int y = 1; y < height - 1; ++y)
    {
      srcLineBelow = srcLine + srcStride;
      for (Int x = startX; x < endX; ++x)
      {
        const SChar signDown  = static_cast<SChar>(saoSgn(srcLine[x] - srcLineBelow[x - 1]));
        const Int   edgeType  = signDown + signUpLine[x];
        resLine[x]            = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
        signUpLine[x - 1]     = static_cast<SChar>(-signDown);
      }
      signUpLine[endX - 1] = static_cast<SChar>(saoSgn(srcLineBelow[endX - 1] - srcLine[endX]));
      srcLine += srcStride;
      resLine += resStride;
    }

    srcLineBelow             = srcLine + srcStride;
    const Int lastLineStartX = avail.belowLeft ? 0 : 1;
    const Int lastLineEndX   = avail.below ? endX : 1;
    for (Int x = lastLineStartX; x < lastLineEndX; ++x)
    {
      const Int edgeType = saoSgn(srcLine[x] - srcLineBelow[x - 1]) + signUpLine[x];
      resLine[x]         = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + eoOffset[edgeType]));
    }
    break;
  }
  case SAO_TYPE_BO:
  {
    const Int shiftBits = channelBitDepth - NUM_SAO_BO_CLASSES_LOG2;
    for (Int y = 0; y < height; ++y)
    {
      for (Int x = 0; x < width; ++x)
      {
        resLine[x] = static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, srcLine[x] + offset[srcLine[x] >> shiftBits]));
      }
      srcLine += srcStride;
      resLine += resStride;
    }
    break;
  }
  default:
    assert(false && "Unsupported SAO type");
    break;
  }
}

void SampleAdaptiveOffset::offsetSubBlock(Int                     channelBitDepth,
                                          Int                     typeIdx,
                                          const Int*              offset,
                                          CPelBuf                 srcWindow,
                                          Position                srcWindowOrig,
                                          PelBuf                  dstPlane,
                                          const Area&             ctuCompArea,
                                          const Area&             subCompArea,
                                          const SaoBoundaryAvail& avail)
{
  const Area clipped = subCompArea.clipTo(static_cast<uint32_t>(ctuCompArea.x) + ctuCompArea.width,
                                          static_cast<uint32_t>(ctuCompArea.y) + ctuCompArea.height);
  if (clipped.empty())
  {
    return;
  }
  assert(clipped.x >= ctuCompArea.x && clipped.y >= ctuCompArea.y);

  const Int maxSampleValueIncl = (1 << channelBitDepth) - 1;
  const Int ctuW               = static_cast<Int>(ctuCompArea.width);
  const Int ctuH               = static_cast<Int>(ctuCompArea.height);
  const Int winOffsetX         = ctuCompArea.x - srcWindowOrig.x;
  const Int winOffsetY         = ctuCompArea.y - srcWindowOrig.y;

  const Int relX0 = clipped.x - ctuCompArea.x;
  const Int relY0 = clipped.y - ctuCompArea.y;
  const Int relX1 = relX0 + static_cast<Int>(clipped.width);
  const Int relY1 = relY0 + static_cast<Int>(clipped.height);

  const Int startX = avail.left ? 0 : 1;
  const Int endX   = avail.right ? ctuW : (ctuW - 1);
  const Int startY = avail.above ? 0 : 1;
  const Int endY   = avail.below ? ctuH : (ctuH - 1);

  for (Int ly = relY0; ly < relY1; ++ly)
  {
    const Int  gy     = ctuCompArea.y + ly;
    const Int  wy     = ly + winOffsetY;
    const Pel* srcRow = srcWindow.buf + static_cast<ptrdiff_t>(wy) * srcWindow.stride + winOffsetX;
    const Pel* srcAbv = (wy > 0) ? (srcRow - srcWindow.stride) : nullptr;
    const Pel* srcBlw = (wy + 1 < static_cast<Int>(srcWindow.height)) ? (srcRow + srcWindow.stride) : nullptr;
    Pel*       dstRow = dstPlane.row(static_cast<uint32_t>(gy)) + ctuCompArea.x;

    for (Int lx = relX0; lx < relX1; ++lx)
    {
      const Pel curPel = srcRow[lx];
      bool      apply  = false;
      Int       delta  = 0;

      switch (typeIdx)
      {
      case SAO_TYPE_EO_0:
        if (lx >= startX && lx < endX)
        {
          const Int edgeType = saoSgn(curPel - srcRow[lx - 1]) + saoSgn(curPel - srcRow[lx + 1]);
          delta              = offset[2 + edgeType];
          apply              = true;
        }
        break;
      case SAO_TYPE_EO_90:
        if (ly >= startY && ly < endY)
        {
          assert(srcAbv != nullptr && srcBlw != nullptr);
          const Int edgeType = saoSgn(curPel - srcAbv[lx]) + saoSgn(curPel - srcBlw[lx]);
          delta              = offset[2 + edgeType];
          apply              = true;
        }
        break;
      case SAO_TYPE_EO_135:
      {
        if (ly == 0)
        {
          const Int firstX0 = avail.aboveLeft ? 0 : 1;
          const Int firstX1 = avail.above ? endX : 1;
          apply             = (lx >= firstX0 && lx < firstX1);
        }
        else if (ly == ctuH - 1)
        {
          const Int lastX0 = avail.below ? startX : (ctuW - 1);
          const Int lastX1 = avail.belowRight ? ctuW : (ctuW - 1);
          apply            = (lx >= lastX0 && lx < lastX1);
        }
        else
        {
          apply = (lx >= startX && lx < endX);
        }
        if (apply)
        {
          assert(srcAbv != nullptr && srcBlw != nullptr);
          const Int edgeType = saoSgn(curPel - srcAbv[lx - 1]) + saoSgn(curPel - srcBlw[lx + 1]);
          delta              = offset[2 + edgeType];
        }
        break;
      }
      case SAO_TYPE_EO_45:
      {
        if (ly == 0)
        {
          const Int firstX0 = avail.above ? startX : (ctuW - 1);
          const Int firstX1 = avail.aboveRight ? ctuW : (ctuW - 1);
          apply             = (lx >= firstX0 && lx < firstX1);
        }
        else if (ly == ctuH - 1)
        {
          const Int lastX0 = avail.belowLeft ? 0 : 1;
          const Int lastX1 = avail.below ? endX : 1;
          apply            = (lx >= lastX0 && lx < lastX1);
        }
        else
        {
          apply = (lx >= startX && lx < endX);
        }
        if (apply)
        {
          assert(srcAbv != nullptr && srcBlw != nullptr);
          const Int edgeType = saoSgn(curPel - srcAbv[lx + 1]) + saoSgn(curPel - srcBlw[lx - 1]);
          delta              = offset[2 + edgeType];
        }
        break;
      }
      case SAO_TYPE_BO:
      {
        const Int shiftBits = channelBitDepth - NUM_SAO_BO_CLASSES_LOG2;
        delta               = offset[curPel >> shiftBits];
        apply               = true;
        break;
      }
      default:
        assert(false && "Unsupported SAO type");
        break;
      }

      dstRow[lx] = apply ? static_cast<Pel>(Clip3<Int>(0, maxSampleValueIncl, curPel + delta)) : curPel;
    }
  }
}

void SampleAdaptiveOffset::offsetCTU(Int                                                 ctuRsAddr,
                                     const std::array<SaoPaddedPlane, MAX_NUM_COMPONENT>& srcPlanes,
                                     Picture&                                            pic,
                                     SAOBlkParam&                                        saoBlkParam)
{
  const Int numberOfComponents = static_cast<Int>(getNumberValidComponents(m_chromaFormatIDC));
  bool      allOff             = true;
  for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
  {
    if (saoBlkParam[compIdx].modeIdc != SAO_MODE_OFF)
    {
      allOff = false;
      break;
    }
  }
  if (allOff)
  {
    return;
  }

  const SaoBoundaryAvail avail  = pic.deriveLoopFilterBoundaryAvail(ctuRsAddr);
  const Int              yPos   = (ctuRsAddr / m_numCTUInWidth) * m_maxCUHeight;
  const Int              xPos   = (ctuRsAddr % m_numCTUInWidth) * m_maxCUWidth;
  const Int              height = (yPos + m_maxCUHeight > m_picHeight) ? (m_picHeight - yPos) : m_maxCUHeight;
  const Int              width  = (xPos + m_maxCUWidth > m_picWidth) ? (m_picWidth - xPos) : m_maxCUWidth;
  const BitDepths&       depths = pic.slice(0).sps.bitDepths;

  for (Int compIdx = 0; compIdx < numberOfComponents; ++compIdx)
  {
    const ComponentID component = ComponentID(compIdx);
    const SAOOffset&  ctbOffset = saoBlkParam[compIdx];
    if (ctbOffset.modeIdc == SAO_MODE_OFF)
    {
      continue;
    }

    const UInt  csx      = getComponentScaleX(component, pic.chromaFormat);
    const UInt  csy      = getComponentScaleY(component, pic.chromaFormat);
    const Area  compArea(static_cast<uint32_t>(xPos) >> csx,
                         static_cast<uint32_t>(yPos) >> csy,
                         static_cast<uint32_t>(width) >> csx,
                         static_cast<uint32_t>(height) >> csy);
    const CPelBuf srcBlk = srcPlanes[compIdx].view().subBuf(compArea);
    PelBuf        resBlk = pic.recBuf(component).subBuf(compArea);

    offsetBlock(depths.recon[toChannelType(component)],
                ctbOffset.typeIdc,
                ctbOffset.offset,
                srcBlk,
                resBlk,
                avail);
  }
}

SAOOffset::SAOOffset()
{
  reset();
}

SAOOffset::~SAOOffset() = default;

void SAOOffset::reset()
{
  modeIdc     = SAO_MODE_OFF;
  typeIdc     = -1;
  typeAuxInfo = -1;
  std::memset(offset, 0, sizeof(Int) * MAX_NUM_SAO_CLASSES);
}

const SAOOffset& SAOOffset::operator=(const SAOOffset& src)
{
  modeIdc     = src.modeIdc;
  typeIdc     = src.typeIdc;
  typeAuxInfo = src.typeAuxInfo;
  std::memcpy(offset, src.offset, sizeof(Int) * MAX_NUM_SAO_CLASSES);
  return *this;
}

SAOBlkParam::SAOBlkParam()
{
  reset();
}

SAOBlkParam::~SAOBlkParam() = default;

void SAOBlkParam::reset()
{
  for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
  {
    offsetParam[compIdx].reset();
  }
}

const SAOBlkParam& SAOBlkParam::operator=(const SAOBlkParam& src)
{
  for (Int compIdx = 0; compIdx < MAX_NUM_COMPONENT; ++compIdx)
  {
    offsetParam[compIdx] = src.offsetParam[compIdx];
  }
  return *this;
}
