"""Use actual available neighbours for the fast-path HLS shortlist."""
HEADER='#include "blocks/decision/rmd_trace.h"\n'
PRE=('m_pre.runCtuPreAnalysis(preCfg, orgY.buf, orgY.stride, m_scratch);','hwPre(m_pre,preCfg,orgY);')
RANK=[
    ('#include "IntraRdoSearch.h"',HEADER+'#include "IntraRdoSearch.h"'),
    ('  auto rankMode =', '  unsigned scores[35]={};\n  auto rankMode ='),
    ('    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);',
     '    scores[mode]=had;\n    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);'),
    ('  return k;\n}\n\nvoid IntraRdoSearch::intraCodingTuBlock','''  unsigned angles[5], satd[10], result[3];
  for(int i=0;i<5;i++) angles[i]=table.angModes[slot][i];
  for(int i=0;i<7;i++) satd[i]=table.satd[slot][i];
  for(int i=0;i<3;i++) satd[7+i]=scores[outMpm[i]];
  unsigned rate[2]={unsigned(m_rateTable.intraLumaPredModeBits[0]),unsigned(m_rateTable.intraLumaPredModeBits[1])};
  int check[3];
  requireKernel(shortlist(rmd::left,rmd::above,slice.sliceQp,puArea.width,angles,satd,rate,result,check)==k);
  for(int i=0;i<3;i++) requireKernel(check[i]==outMpm[i]);
#ifdef EDABK_CU_TRACE
  rmd::modes(slice.sliceQp,puArea.width,slot,count-baseCount,satd,rate,check,k,result);
#endif
  for(int i=0;i<k;i++) {requireKernel(result[i]==outModes[i]); outModes[i]=result[i];}
  return k;
}

void IntraRdoSearch::intraCodingTuBlock'''),
]


def neighbors(lib,work):
    code=(lib/'CommonLib/UnitTools.cpp').read_text()
    site='  if (leftDir == aboveDir)'
    if code.count(site)!=1:
        raise ValueError('Check MPM anchor')
    probe='  rmd::left=leftCU ? leftDir : -1;\n  rmd::above=aboveCU ? aboveDir : -1;\n'
    target=work/'UnitTools.cpp'
    target.write_text(HEADER+code.replace(site,probe+site))
    return target


def adapt(code):
    anchor='  const Size        tuSize(origBlk.width, origBlk.height);'
    for old,new in RANK+[(anchor,anchor+'\n  rmd::trial(origBlk.width,useTransformSkip);')]:
        if code.count(old)!=1:
            raise ValueError('Check RMD anchor '+old)
        code=code.replace(old,new)
    return '#include "adapters.h"\n'+code
