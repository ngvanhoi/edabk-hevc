#pragma once

#include "CommonLib/CommonDef.h"
#include "CommonLib/QuantRDOQ.h"
#include "CommonLib/Unit.h"

#include <array>
#include <vector>

class PelStorage;
class Picture;
class RdCost;
class Slice;
class TrQuant;
struct CabacRdState;

struct CuCandidate
{
  CodingUnit                                         cu;
  std::array<std::vector<TCoeff>, MAX_NUM_COMPONENT> coeffs;
  UInt                                               totalBits = 0;
  UInt                                               totalBins = 0;
  Distortion                                         totalDist = 0;
  Double                                             totalCost = MAX_DOUBLE;
};

class IntraSearch
{
public:
  IntraSearch(TrQuant&      trQuant,
              const RdCost& rdCost,
              CabacRdState& cabacRd,
              bool          fastUdiUseMpm = true,
              UInt          rdPenalty     = 0);

  void estIntraPredLumaQT(Picture&          pic,
                          const Slice&      slice,
                          const PelStorage& orig,
                          PelStorage&       reco,
                          CuCandidate&      cand);

  void estIntraPredChromaQT(Picture&          pic,
                            const Slice&      slice,
                            const PelStorage& orig,
                            PelStorage&       reco,
                            CuCandidate&      cand);

private:
  void initIntraPattern(const Picture&    pic,
                        const Slice&      slice,
                        ComponentID       compID,
                        const Area&       tbLumaArea,
                        UInt              ctuRsAddr,
                        Bool              bFilterRefSamples,
                        const CodingUnit& activeCandCU);

  Int selectLumaRoughModes(const Picture&    pic,
                           const Slice&      slice,
                           const Area&       puArea,
                           CPelBuf           origPu,
                           UInt              puIdx,
                           Double            sqrtLambdaForFirstPass,
                           const CuCandidate& cand,
                           UInt              uiRdModeList[FAST_UDI_MAX_RDMODE_NUM]);

  void intraCodingTUBlock(Picture&          pic,
                          const Slice&      slice,
                          ComponentID       compID,
                          const Area&       tuLumaArea,
                          UInt              trDepthForCbfCtx,
                          bool              useTransformSkip,
                          CPelBuf           origBlk,
                          PelBuf            recoBlk,
                          const CodingUnit& activeCandCU,
                          TCoeff*           coeffOut,
                          bool&             cbfOut,
                          Distortion&       distOut,
                          Int               default0Save1Load2 = 0);

  void recurIntraCodingLumaQT(Picture&              pic,
                              const Slice&          slice,
                              const PelStorage&     orig,
                              Distortion&           ruiDistY,
                              Bool                  bCheckFirst,
                              Double&               dRDCost,
                              CuCandidate&          cand,
                              const Area&           nodeArea,
                              UInt                  trDepth,
                              UInt                  puIdx,
                              const Int             lumaPred[NUM_MOST_PROBABLE_MODES],
                              std::vector<RQTNode>& outSubtree);

  void recurIntraChromaCodingQT(Picture&          pic,
                                const Slice&      slice,
                                const PelStorage& orig,
                                PelStorage&       reco,
                                Distortion&       ruiDist,
                                CuCandidate&      cand,
                                Int               nodeIdx);

  void loadCabac(UInt depth, Int slot);
  void storeCabac(UInt depth, Int slot);

  TrQuant&                                                m_trQuant;
  const RdCost&                                           m_rdCost;
  CabacRdState&                                           m_cabacRd;
  bool                                                    m_fastUdiUseMpm = true;
  UInt                                                    m_rdPenalty     = 0;
  std::vector<Pel>                                        m_unfilteredRef;
  std::vector<Pel>                                        m_filteredRef;
  std::array<std::vector<Pel>, MAX_NUM_COMPONENT>         m_sharedPredTransformSkip;
  std::vector<Pel>                                        m_scratchPred;
  std::vector<Pel>                                        m_scratchResi;
  std::vector<Pel>                                        m_scratchReco;
};
