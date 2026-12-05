/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#ifndef EDABK_HEVC_COMMONLIB_UNITTOOLS_H
#define EDABK_HEVC_COMMONLIB_UNITTOOLS_H

#include "PictureCodingStructure.h"

#include <array>
#include <cstdint>

inline bool areSameSliceAndTile(uint32_t curSliceStartCtuTsAddr, uint32_t curTileIdx, const CodingUnit& nb)
{
  return nb.sliceStartCtuTsAddr == curSliceStartCtuTsAddr && nb.tileIdx == curTileIdx;
}

void deriveIntraLumaMPM(const PictureCodingStructure& pcs,
                        Position                      puTopLeft,
                        uint32_t                      curSliceStartCtuTsAddr,
                        uint32_t                      curTileIdx,
                        const CodingUnit*             activeCandCU,
                        std::array<int32_t, 3>&       mpmOut,
                        int32_t*                      uniquePredCountOut = nullptr);

uint32_t querySplitFlagContext(const PictureCodingStructure& pcs,
                               Position                      cuTopLeft,
                               uint8_t                       depth,
                               uint32_t                      curSliceStartCtuTsAddr,
                               uint32_t                      curTileIdx);

void buildIntraRefAvailabilityFlags(const PictureCodingStructure& pcs,
                                    const Area&                   tuLumaArea,
                                    uint32_t                      curCtuRsAddr,
                                    uint32_t                      curSliceStartCtuTsAddr,
                                    uint32_t                      curTileIdx,
                                    bool*                         bNeighborFlagsOut,
                                    int32_t&                      numAvailableOut,
                                    const CodingUnit*             activeCandCU = nullptr);

#endif // EDABK_HEVC_COMMONLIB_UNITTOOLS_H
