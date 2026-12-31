"""Compile a host integration build against the pinned model's two static libraries."""
import subprocess as sp
from pathlib import Path

root=Path('../../../model-gen2.2')
lib=root/'source/Lib'
build=Path('build')
ref=build/'ref22'
def run(*args):
    sp.run(list(map(str,args)),check=True)

def patch(name, replacements):
    code=(lib/'EncoderLib'/name).read_text()
    for old,new in replacements:
        if code.count(old)!=1:
            raise RuntimeError('Model source changed: '+old)
        code=code.replace(old,new)
    (build/name).write_text('#include "adapters.h"\n'+code)

patch('FlatEncCu.cpp',[
    ('  int sp = 0;', '  PartitionTrace trace; int sp = 0;'),
    ('    bool splitWon = false;', '    int id=trace.record(f); bool splitWon = false;'),
    ('        addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, true, f.splitFracBits);',
     '''        auto before=f.splitFracBits;
        addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, true, f.splitFracBits);
        trace.flag[id]=f.splitFracBits-before;'''),
    ('      enforceCtuBinBudget(pic, ctuRsAddr, slice, f);',
     '''      trace.verify(f,std::min(64u,picWidth-unsigned(f.cuArea.x)),std::min(64u,picHeight-unsigned(f.cuArea.y)),slice.sliceQp);
      enforceCtuBinBudget(pic, ctuRsAddr, slice, f);'''),
    ('m_pre.runCtuPreAnalysis(preCfg, orgY.buf, orgY.stride, m_scratch);','hwPre(m_pre,preCfg,orgY);')])
patch('CtuStreamPipeline.cpp',[
    ('filterDeblockSegment(dbfWorkBuf','hwDbf(dbfWorkBuf'),
    ('SampleAdaptiveOffset::offsetSubBlock(','hwSao(')])
patch('IntraRdoSearch.cpp',[
    ('  prepareIntraReferences(reconstructed','  hwRefs(reconstructed'),
    ('  reconstructTuBlock(predBuf, resiBuf, recoBlk','  hwRecon(predBuf, resiBuf, recoBlk'),
    ('  reconstructTuBlock(predBuf, resiBuf, ctuRecBuf','  hwRecon(predBuf, resiBuf, ctuRecBuf'),
    ('  auto rankMode =', '  unsigned scores[35]={};\n  auto rankMode ='),
    ('    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);',
     '    scores[mode]=had;\n    const uint32_t bits = StaticRateEstimator::estimateLumaModeFracBits(m_rateTable, mode, outMpm);'),
    ('  return k;\n}\n\nvoid IntraRdoSearch::intraCodingTuBlock','''  unsigned angles[5], satd[10], result[3];
  for(int i=0;i<5;i++) angles[i]=table.angModes[slot][i];
  for(int i=0;i<7;i++) satd[i]=table.satd[slot][i];
  for(int i=0;i<3;i++) satd[7+i]=scores[outMpm[i]];
  unsigned rate[2]={unsigned(m_rateTable.intraLumaPredModeBits[0]),unsigned(m_rateTable.intraLumaPredModeBits[1])};
  int check[3];
  // Distinct first two MPMs also describe a neighbor pair except for equal angular neighbors.
  int second=(outMpm[0]>1 && outMpm[2]>1) ? outMpm[0] : outMpm[1];
  requireKernel(shortlist(outMpm[0],second,slice.sliceQp,puArea.width,angles,satd,rate,result,check)==k);
  for(int i=0;i<3;i++) requireKernel(check[i]==outMpm[i]);
  for(int i=0;i<k;i++) {requireKernel(result[i]==outModes[i]); outModes[i]=result[i];}
  return k;
}

void IntraRdoSearch::intraCodingTuBlock'''),
    ('const uint64_t modeCost = FixedPointRdCost::calcRdCostFracBitsQ16(modeFracBits, modeDistY, m_trialCu.qp);',
     '''uint64_t modeCost, ds[5]={modeDistY}, bs[5]={modeFracBits};
      requireKernel(decide(m_trialCu.qp,1,ds,bs,modeCost)==0);''')])
flags=['g++','-std=c++17','-O2','-DNDEBUG','-I.',f'-I{lib}',f'-I{lib}/EncoderLib','-Ibuild/lib']
# Namespace the staged operator symbols so the unmodified Golden Model remains linkable.
names='QpParam quantIntParallelRdoq getSigCoeffGroupCtxInc getSigCtxInc calcPatternSigCtx g_quantScales ctxIndMap4x4 g_uiGroupIdx'.split()
run(*flags,'-Ibuild/lib/CommonLib',*['-D'+n+'=staged_'+n for n in names],
    '-c','blocks/tq/parallel_quant.cpp','-o','build/parallel.o')
tr=(lib/'CommonLib/TrQuant.cpp').read_text().replace('quantIntParallelRdoq(params','hwParallel(params')
(build/'TrQuant.cpp').write_text('#include "parallel_adapter.h"\n'+tr)
objects=sorted((ref/'source/App/EncApp/CMakeFiles/EncApp.dir').glob('*.obj'))
# Reuse the repository's CU syntax trace and replay after byte alignment.
import sys
if '--trace' in sys.argv:
    # Record the offset of each CTU in the ordered TU trial stream. This
    # sidecar supplies measurement boundaries only, never mode decisions.
    flat=build/'FlatEncCu.cpp'
    point='PartitionTrace trace; int sp = 0;'
    assert flat.read_text().count(point)==1
    flat.write_text('#include "trials.h"\n'+flat.read_text().replace(point,'''if (std::getenv("EDABK_HW_CAPTURE")) {
    static std::ofstream starts("ctu.starts");
    starts << trialOffset() << '\\n';
    if (!starts) throw std::runtime_error("CTU offset write failed");
  }
  '''+point))
    search=build/'IntraRdoSearch.cpp'
    text=search.read_text()
    # Pair only adjacent independent work in the mode search. A multi-leaf
    # luma candidate may use its preceding leaf's reconstructed reference.
    for site,condition in [
        ('intraCodingTuBlock(pic, slice, COMPONENT_Y, nodeArea, node.trDepth, false,',
         'numPuLeaves == 1 && modeIdx % 2 == 0 && modeIdx + 1 < numModes'),
        ('intraCodingTuBlock(pic, slice, compID, node.lumaArea, trDepthCbfCtx, false,\n                           origBlk, recoBlk, candCoeff, leafCbfTmp,',
         'ch == COMPONENT_Cb && numComps > COMPONENT_Cr')]:
        if text.count(site)!=1:
            raise RuntimeError('Missing candidate loop: '+site)
        text=text.replace(site,'pairNextTrial() = '+condition+';\n        '+site)
    start=text.index('  m_trQuant.forwardBlockFixedPoint(')
    end=text.index('  const Int qpOff =',start)
    trial=text[start:end]
    decl='  PelBuf recPicBuf = targetRecSubBuf(pic, compID, lumaToComponent420(tuLumaArea, compID));'
    assert trial.count(decl)==1
    search.write_text('#include "trials.h"\n'+text[:start]+decl+'''
  if(loadTrial(coefficients,recoBlk,recPicBuf,uiAbsSum)) {
      cbfOut=uiAbsSum>0;
  } else {
''' +trial.replace(decl,'')+'''
    recordTrial(quantParams,m_rateTable,m_trialCu.qp,cQP.Qp,chMode,m_scratch.unfilteredRef.data(),
                origBlk,coefficients,recoBlk,uiAbsSum);
  }
'''+text[end:])
    patch('EncLib.cpp', [
        ('#include "BinEncoder.h"','#include "cabac_trace.h"'),
        ('BinEncoder              binEncoder;', 'CabacTraceEncoder        binEncoder;')])
    patch('EncSlice.cpp', [
        ('#include "EncSlice.h"', '#include "EncSlice.h"\n#include "cabac_replay.h"'),
        ('    substreams[uiSubStrm].writeByteAlignment();',
         '    substreams[uiSubStrm].writeByteAlignment();\n    replayCabac(substreams[uiSubStrm]);')])
    patch('CABACWriter.cpp',[
        ('#include "CABACWriter.h"', '#include "CABACWriter.h"\n#include "ctu_trace.h"'),
        ('  auto splitFlag = ','''  CabacSyntaxTrace syntax(m_binEncoder);
  if (syntax) traceCtu(syntax, pcs, ctuAddr, sliceStartTsAddr, tileIdx, isLastCtuInSegment,
                       cfg.useTransformSkip, cfg.log2MaxTransformSkipBlockSize, cfg.signDataHidingEnabled);
  auto splitFlag = '''),
        ('  bool isLeftMerge  = false;', '''  CabacSyntaxTrace syntax(m_binEncoder);
  if (syntax) traceSao(syntax, saoBlkParam, sliceEnabled, leftMergeAvail, aboveMergeAvail, onlyEstMergeInfo);
  bool isLeftMerge  = false;''')])
    objects.extend([build/name for name in ('EncLib.cpp','EncSlice.cpp','CABACWriter.cpp')])
    flags.append('-I../../sim/golden')

run(*flags,*objects,f'-I{lib}/CommonLib','build/parallel.o','build/TrQuant.cpp',build/'FlatEncCu.cpp',build/'CtuStreamPipeline.cpp',build/'IntraRdoSearch.cpp',
    'blocks/decision/partition.cpp','blocks/preanalysis/preanalysis.cpp','blocks/decision/shortlist.cpp','blocks/decision/decide.cpp','blocks/reconstruction/references.cpp','blocks/reconstruction/reconstruct.cpp','blocks/filters/deblock.cpp',
    'blocks/filters/sao.cpp','blocks/dma/transfer.cpp','build/lib/EncoderLib/IntraPreAnalysis.cpp','build/lib/CommonLib/IntraPrediction.cpp',
    ref/'lib/libEncoderLib.a',ref/'lib/libCommonLib.a','-o',build/('trace.exe' if '--trace' in sys.argv else 'hybrid.exe'))
