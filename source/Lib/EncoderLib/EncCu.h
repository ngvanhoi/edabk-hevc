#pragma once

#include "CommonLib/Buffer.h"
#include "CommonLib/CommonDef.h"
#include "EncSlice.h"
#include "IntraSearch.h"

#include <array>
#include <cstdint>

class Picture;
class RdCost;
class Slice;
class TrQuant;
struct CabacRdState;
struct CuSubtree;

class EncCu : public CtuCompressor
{
public:
  EncCu(TrQuant&      trQuant,
        const RdCost& rdCost,
        UInt          ctuSize          = 64,
        UInt          maxTotalCuDepth  = 4,
        bool          fastUdiUseMpm    = true,
        UInt          rdPenalty        = 0);

  void compressCtu(Picture& pic, UInt ctuRsAddr, const Slice& slice, CabacRdState& cabacRd) override;

private:
  void loadCabac(CabacRdState& cabacRd, uint32_t depth, Int slot);
  void storeCabac(CabacRdState& cabacRd, uint32_t depth, Int slot);
  void copyCabac(CabacRdState& cabacRd, uint32_t dstDepth, Int dstSlot, uint32_t srcDepth, Int srcSlot);

  void addSplitFlagCost(const Picture& pic, const Slice& slice, CabacRdState& cabacRd,
                        const Area& cuArea, uint32_t depth, bool splitFlag,
                        UInt& totalBits, UInt& totalBins);

  void compressCu(Picture&      pic,
                  const Slice&  slice,
                  UInt          ctuRsAddr,
                  const Area&   cuArea,
                  uint32_t      depth,
                  CabacRdState& cabacRd,
                  CuSubtree&    outBestSubtree,
                  Double&       outBestCost,
                  UInt&         outBestBits,
                  UInt&         outBestBins,
                  Distortion&   outBestDist);

  void checkIntraMode(Picture&      pic,
                      const Slice&  slice,
                      UInt          ctuRsAddr,
                      const Area&   cuArea,
                      uint32_t      depth,
                      PartSize      partSize,
                      CabacRdState& cabacRd,
                      CuSubtree&    bestSubtree,
                      Double&       bestCost,
                      UInt&         bestBits,
                      UInt&         bestBins,
                      Distortion&   bestDist);

  TrQuant&                m_trQuant;
  const RdCost&           m_rdCost;
  bool                    m_fastUdiUseMpm = true;
  UInt                    m_rdPenalty     = 0;
  std::vector<PelStorage> m_origYuv;
  std::vector<PelStorage> m_recoYuvBest;
  std::vector<PelStorage> m_recoYuvTemp;
};
