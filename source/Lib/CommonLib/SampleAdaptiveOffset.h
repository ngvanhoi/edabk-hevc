/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_SAMPLEADAPTIVEOFFSET_H
#define EDABK_HEVC_COMMONLIB_SAMPLEADAPTIVEOFFSET_H

#include "Buffer.h"
#include "CommonDef.h"

#include <array>
#include <vector>

class Picture;
struct SAOBlkParam;

struct SaoBoundaryAvail
{
  bool left       = false;
  bool right      = false;
  bool above      = false;
  bool below      = false;
  bool aboveLeft  = false;
  bool aboveRight = false;
  bool belowLeft  = false;
  bool belowRight = false;
};

struct SaoPaddedPlane
{
  static constexpr UInt Margin = 2u;

  UInt             width  = 0;
  UInt             height = 0;
  UInt             stride = 0;
  std::vector<Pel> data;

  void allocate(UInt w, UInt h);
  void release();
  void copyAndExtendBorder(CPelBuf src);

  PelBuf  view();
  CPelBuf view() const;
};

class SampleAdaptiveOffset
{
public:
  static constexpr Int MaxSaoTruncatedBitDepth = 10;

  SampleAdaptiveOffset()          = default;
  virtual ~SampleAdaptiveOffset() = default;

  static Int getMaxOffsetQVal(Int channelBitDepth)
  {
    return (1 << (std::min<Int>(channelBitDepth, MaxSaoTruncatedBitDepth) - 5)) - 1;
  }

  void create(Int          picWidth,
              Int          picHeight,
              ChromaFormat format,
              UInt         maxCUWidth,
              UInt         maxCUHeight,
              UInt         lumaBitShift,
              UInt         chromaBitShift);
  void destroy();

  void invertQuantOffsets(ComponentID compIdx,
                          Int         typeIdc,
                          Int         typeAuxInfo,
                          Int*        dstOffsets,
                          const Int*  srcOffsets) const;

  void reconstructBlkSAOParam(SAOBlkParam& recParam, SAOBlkParam* mergeList[NUM_SAO_MERGE_TYPES]) const;

  void offsetBlock(Int                     channelBitDepth,
                   Int                     typeIdx,
                   const Int*              offset,
                   CPelBuf                 src,
                   PelBuf                  res,
                   const SaoBoundaryAvail& avail);

  static void offsetSubBlock(Int                     channelBitDepth,
                             Int                     typeIdx,
                             const Int*              offset,
                             CPelBuf                 srcWindow,
                             Position                srcWindowOrig,
                             PelBuf                  dstPlane,
                             const Area&             ctuCompArea,
                             const Area&             subCompArea,
                             const SaoBoundaryAvail& avail);

  Int getMergeList(const Picture& pic,
                   Int            ctuRsAddr,
                   SAOBlkParam*   blkParams,
                   SAOBlkParam*   mergeList[NUM_SAO_MERGE_TYPES]) const;

  void offsetCTU(Int                                                 ctuRsAddr,
                 const std::array<SaoPaddedPlane, MAX_NUM_COMPONENT>& srcPlanes,
                 Picture&                                            pic,
                 SAOBlkParam&                                        saoBlkParam);

protected:
  UInt                                           m_offsetStepLog2[MAX_NUM_COMPONENT]{};
  std::array<SaoPaddedPlane, MAX_NUM_COMPONENT>  m_tempPlanes;
  Int                                            m_picWidth        = 0;
  Int                                            m_picHeight       = 0;
  Int                                            m_maxCUWidth      = 0;
  Int                                            m_maxCUHeight     = 0;
  Int                                            m_numCTUInWidth   = 0;
  Int                                            m_numCTUInHeight  = 0;
  Int                                            m_numCTUsPic      = 0;
  ChromaFormat                                   m_chromaFormatIDC = CHROMA_420;
  std::vector<SChar>                             m_signLineBuf1;
  std::vector<SChar>                             m_signLineBuf2;
};

#endif
