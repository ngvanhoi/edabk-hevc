"""Stage a C++14-compatible snapshot for Vitis 2024.2 without editing the model."""
from pathlib import Path
import shutil, subprocess
src=Path('../../../model-gen2.2/source/Lib')
out=Path('build/lib')
rev=subprocess.check_output(['git','-C',str(src),'rev-parse','HEAD'], text=True).strip()
if rev!='7400f1b9630764537bb9052fdecd59f617ce21b7':
    raise SystemExit('Expected model 7400f1b, found '+rev)
if subprocess.check_output(['git','-C',str(src.parents[1]),'status','--porcelain','--','source','cfg','CMakeLists.txt']):
    raise SystemExit('Modified model sources or cfg. Use a clean gen2.2 worktree.')
for group in ['CommonLib','EncoderLib']:
    (out/group).mkdir(parents=True,exist_ok=True)
    for p in (src/group).glob('*.h'):
        shutil.copyfile(p,out/group/p.name)
for name in ['CommonLib/IntraPrediction','CommonLib/RdCost','CommonLib/DeblockingFilter','EncoderLib/IntraPreAnalysis']:
    p=Path(name+'.cpp')
    shutil.copyfile(src/p,out/p)
p=out/'CommonLib/Rom.h'
s=p.read_text()
s=s[:s.index('[]() constexpr')]+'{'+','.join(str({4:0,8:1,16:2,32:3,64:4}.get(i,-1)) for i in range(65))+'};\n'+s[s.index('static_assert'):]
p.write_text(s)
p=out/'CommonLib/RdCost.h'
s=p.read_text()
p.write_text(s[:s.index('constexpr bool allFitIn17Bits')]+s[s.index('inline constexpr std::array<uint32_t, 52> kChromaWeightQ12'):])
p=out/'EncoderLib/IntraPreAnalysis.cpp'
s=p.read_text()
s=s.replace('std::array<int32_t, 52> t{};', 'int32_t t[52]{};').replace('return t;', 'return {'+','.join('t[%d]'%i for i in range(52))+'};')
p.write_text(s)
# Keep only the stateless pixel operation. The enclosing model owns picture vectors.
def block(text, start, end):
    i=text.index(start)
    return text[i:text.index(end,i)+len(end)]
s=(src/'CommonLib/SampleAdaptiveOffset.cpp').read_text()
h=(src/'CommonLib/SampleAdaptiveOffset.h').read_text()
(out/'sao.inc').write_text('#include "CommonLib/Buffer.h"\n'+block(h,'struct SaoBoundaryAvail','\n};')+'\n'+
    block(s,'inline Int saoSgn','\n}')+'\n'+block(s,'void SampleAdaptiveOffset::offsetSubBlock','\n}').replace('SampleAdaptiveOffset::','')+'\n')
with (out/'CommonLib/DeblockingFilter.cpp').open('a') as f:
    f.write('\n'+block((src/'CommonLib/Rom.cpp').read_text(),'const UChar g_aucChromaScale','\n};')+'\n')
# HLS rejects pointer muxes across independent memories. Select scalar data instead.
p=out/'EncoderLib/IntraPreAnalysis.cpp'
s=p.read_text().replace('predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf', '''Pel selected[129*129];
      for (unsigned j=0;j<roiWidth;j++) {
        selected[j]=bUseFilter ? filteredBuf.at(j,0) : unfilteredBuf.at(j,0);
        selected[j*roiWidth]=bUseFilter ? filteredBuf.at(0,j) : unfilteredBuf.at(0,j);
      }
      predictIntra(CPelBuf(selected,roiWidth,roiWidth,roiHeight), predBuf''')
p.write_text(s)
p=out/'CommonLib/IntraPrediction.cpp'
s=p.read_text()
s=s[:s.index('  Pel* refMain;')]+'''  Pel mainLine[193], sideLine[129];
  Pel* refMain=mainLine+64;
  Pel* refSide=sideLine;
  for (int j=0;j<=2*width;j++) {
    refMain[j]=bIsModeVer ? ref.at(j,0) : ref.at(0,j);
    refSide[j]=bIsModeVer ? ref.at(0,j) : ref.at(j,0);
  }
  for (int k=1;k < -((width*intraPredAngle)>>5);k++)
    refMain[-k]=refSide[(128+k*invAngle)>>8];
  Pel tempArray[MAX_CU_SIZE*MAX_CU_SIZE];
  const Int dstStride=MAX_CU_SIZE;
  Pel *pDst=tempArray;
'''+s[s.index('  if (intraPredAngle == 0)'):]
s=s[:s.index('  // Flip the block')]+'''  for (int y=0;y<height;y++)
    for (int x=0;x<width;x++)
      pTrueDst[y*dstStrideTrue+x]=bIsModeVer ? tempArray[y*dstStride+x] : tempArray[x*dstStride+y];
}

'''+s[s.index('void planar('):]
p.write_text(s)
# Avoid pointer comparisons in the vendor STL implementation of copy_n/fill_n.
s=s.replace('std::fill_n(line, i, previous);','for (int j=0;j<i;++j) line[j]=previous;')
s=s.replace('std::copy_n(line + left, top + 1, ref.row(0));','for (int j=0;j<=top;++j) ref.at(j,0)=line[left+j];')
s=s.replace('std::fill_n(dst.row(y), dst.width, dc);','for (UInt x=0;x<dst.width;++x) dst.at(x,y)=dc;')
p.write_text(s)
# Extract the direct parallel operator and its integer-only context dependencies.
rom=(src/'CommonLib/Rom.cpp').read_text()
ctx=(src/'CommonLib/ContextModelling.cpp').read_text()
ctx=ctx[ctx.index('Int calcPatternSigCtx'):]
ctx=ctx[:ctx.index('std::cerr')]+'return 0;'+ctx[ctx.index('std::exit(1);')+len('std::exit(1);'):]
q=(src/'CommonLib/FixedPointQuant.cpp').read_text()
q=q[:q.index('void StaticRateTable::initForIntraQp')]+q[q.index('namespace\n{\n\nvoid signBitHidingHdqInt'):q.index('TCoeff repairSdhParityMonotonic')]
q=q.replace('#include "Contexts.h"','')
(out/'parallel.inc').write_text(q[:q.index('namespace\n{')]+
    block(rom,'const Int g_quantScales',';')+'\n'+block(rom,'const UInt ctxIndMap4x4','\n};')+'\n'+
    block(rom,'const UInt g_uiGroupIdx','\n};')+'\n'+ctx+'\n'+q[q.index('namespace\n{'):])
# Initialize only live ranges. Large value-initialized scratch arrays otherwise
# become reset loops for thousands of elements that the kernel always overwrites.
p=out/'EncoderLib/IntraPreAnalysis.h'
s=p.read_text()
for member in ['unfilteredRef','filteredRef','pred','m_ctuOrigY','m_ctuLocalEdge','m_preTable',
               'satd','angModes','puFlags','skipCuSplitByEdge','allowTs4x4']:
    s=s.replace(member+'{};',member+';')
p.write_text(s)
p=out/'EncoderLib/IntraPreAnalysis.cpp'
s=p.read_text().replace('std::memcpy(dstRow, srcRow, static_cast<size_t>(clipW) * sizeof(Pel));',
                       'for (unsigned x=0;x<clipW;x++) dstRow[x]=srcRow[x];')
p.write_text(s)
