"""Stage a C++14-compatible snapshot for Vitis 2024.2 without editing the model."""
from pathlib import Path
import re, shutil, subprocess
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
def block(text, start, end):
    i=text.index(start)
    return text[i:text.index(end,i)+len(end)]
with (out/'CommonLib/DeblockingFilter.cpp').open('a') as f:
    f.write('\n'+block((src/'CommonLib/Rom.cpp').read_text(),'const UChar g_aucChromaScale','\n};')+'\n')
# Score directly from the selected reference border in the staged CTU path.
shutil.copyfile('blocks/preanalysis/satd.h',out/'satd.h')
p=out/'EncoderLib/IntraPreAnalysis.cpp'
s='#include "satd.h"\n'+p.read_text()
start=s.index('      predictIntra(bUseFilter ? filteredBuf : unfilteredBuf, predBuf')
end=s.index('      assert(cfg.bitDepth > 8 || had',start)
s=s[:start]+'''      EDABK_BENCH_ADD_STAGE1_SATD_SAMPLES(puW, puH);
      if (i==0 || !constantBorder)
        cachedHad = satd::evaluate(origPu, scratch, uiMode, bUseFilter);
      const Distortion had = cachedHad;
'''+s[end:]
# At the root, a constant top/left reference predicts that same value
# for all seven modes. Do not assume the interior of the PU is constant.
# Keep this check off the hundreds of smaller PUs and out of full RDO.
loop='    for (uint32_t i = 0u; i < kPreAnalysisBaseModes; ++i)'
if s.count(loop)!=1:
    raise ValueError('Check preanalysis scoring loop')
s=s.replace(loop,'''    bool constantBorder = puW==64 && puH==64;
    if (constantBorder) {
      const Pel ref = unfilteredBuf.at(0,0);
      for (unsigned j=0; j<=128; ++j) {
#pragma HLS PIPELINE II=1
        if (unfilteredBuf.at(j,0)!=ref || unfilteredBuf.at(0,j)!=ref ||
            filteredBuf.at(j,0)!=ref || filteredBuf.at(0,j)!=ref) {
          constantBorder=false;
          break;
        }
      }
    }
    Distortion cachedHad=0;
'''+loop)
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
# The table in parallel_adapter.h is already packed in a synchronous PS-loaded
# RAM. Resolve its strides at compile time instead of unpacking it once per TU.
def edit_once(text, old, new):
    if text.count(old)!=1:
        raise RuntimeError('Unexpected Gen 2.2 source at '+old)
    return text.replace(old,new)

fields = [
    ('quantCbpBits', '2'),
    ('sigCoeffGroupBits', 'NUM_SIG_CG_FLAG_CTX', '2'),
    ('sigFlagBits', '2'),
    ('lastXBits', 'MAX_NUM_CHANNEL_TYPE', 'LAST_SIGNIFICANT_GROUPS'),
    ('lastYBits', 'MAX_NUM_CHANNEL_TYPE', 'LAST_SIGNIFICANT_GROUPS'),
    ('greaterOneBits', '2'),
    ('levelAbsBits', '2'),
]
q=q.replace('const StaticRateTable& rateTable','const int rateTable[512]')
offset='0'
layout=[]
for name,*strides in fields:
    index=r'\[(\w+)\]'
    layout.append(f'constexpr unsigned base_{name} = {offset};')
    def address(match):
        pos=match[1]
        for stride,idx in zip(strides,match.groups()[1:]):
            pos=f'({pos} * {stride} + {idx})'
        return f'rateTable[base_{name} + {pos}]'
    q,uses=re.subn(r'rateTable\.'+name+index*(len(strides)+1),address,q)
    if not uses:
        raise RuntimeError('Missing rate field '+name)
    offset=f'base_{name} + sizeof(StaticRateTable::{name})/sizeof(int32_t)'
layout.append(f'static_assert({offset} <= 512, "rate RAM overflow");')
q=q.replace('namespace\n{','namespace\n{\n'+'\n'.join(layout),1)

# A fixed-trip scan can pipeline the RAM reads and multiply. Remember the
# highest qualifying index and clear only the active TU in the same pass.
delta='TCoeff  deltaU[MAX_TU_SIZE * MAX_TU_SIZE]{};'
q=edit_once(q,delta,'')
start=q.index('  Int iLastScanPos = -1;')
end=q.index('  const uint64_t lamPerBit',start)
q=q[:start]+'''  TCoeff deltaU[MAX_TU_SIZE * MAX_TU_SIZE];
  Int iLastScanPos = -1;
  for (UInt i=0; i<uiMaxNumCoeff; ++i) {
#pragma HLS PIPELINE II=1
    const UInt pos=codingParameters.scan[i];
    if (Int64(std::abs(plSrcCoeff[pos])) * qScale >= halfStep)
      iLastScanPos = i;
    piDstCoeff[i] = 0;
    deltaU[i] = 0;
  }
  if (iLastScanPos < 0) return;
  EDABK_BENCH_INC_RDOQ();

'''+q[end:]
for member in ['costCoeff','costSig','costCoeff0','cgLevelDouble','cgPreLevel',
               'predC1','predC2','predC1Idx','predC2Idx','predGoRice']:
    size='MAX_TU_SIZE * MAX_TU_SIZE' if member.startswith('cost') else '16'
    q=edit_once(q,member+'['+size+']{};',member+'['+size+'];')
q=edit_once(q,'int64_t currCostSig  = 0;', 'codedCostSig = 0;\n  int64_t currCostSig  = 0;')
q=edit_once(q,'costCoeffGroupSig[MLS_GRP_NUM]{};', 'costCoeffGroupSig[MLS_GRP_NUM];')
q=edit_once(q,'IntCoeffGroupRDStats rdStats;', 'costCoeffGroupSig[iCGScanPos] = 0;\n    IntCoeffGroupRDStats rdStats;')
q=edit_once(q,'uiSigCoeffGroupFlag[MLS_GRP_NUM]{};', '''uiSigCoeffGroupFlag[MLS_GRP_NUM];
  for (UInt i=0; i<(uiMaxNumCoeff >> MLS_CG_SIZE); ++i) {
#pragma HLS PIPELINE II=1
    uiSigCoeffGroupFlag[i] = 0;
  }''')
q=edit_once(q,'predC1[iScanPosinCG]     = pC1;', '#pragma HLS PIPELINE II=2\n      predC1[iScanPosinCG] = pC1;')
q=edit_once(q,'const UInt   blkPos = codingParameters.scan[scanPos];',
            '#pragma HLS PIPELINE II=2\n    const UInt   blkPos = codingParameters.scan[scanPos];')
q=edit_once(q,'const Int   iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;',
            '#pragma HLS PIPELINE II=1\n      const Int   iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;')
# Main 8-bit uses unrestricted Rice codes. After removing the short prefix,
# k increments consume (2**k - 1) << rice. Count those thresholds in parallel.
# The largest input level is 32767. The hardware wrapper always selects Main.
start=q.index('    else if (useLimitedPrefixLength)')
end=q.index('    if (c1Idx < C1FLAG_NUMBER)',start)
q=q[:start]+'''    else
    {
      assert(!useLimitedPrefixLength && maxLog2TrDynamicRange == 15);
      const UInt scaled = (symbol >> uiAbsGoRice) - COEF_REMAIN_BIN_REDUCTION + 1u;
      UInt extra = 0;
      for (unsigned k=1; k<15; ++k) {
#pragma HLS UNROLL
        extra += scaled >= (1u << k);
      }
      iRate += static_cast<int32_t>(COEF_REMAIN_BIN_REDUCTION + uiAbsGoRice + 2*extra + 1u) << 15;
    }

'''+q[end:]
# Evaluate max and max-1 concurrently, keeping the model's strict tie order.
q=edit_once(q,'''  for (Int absLevel = static_cast<Int>(maxAbsLevel); absLevel >= static_cast<Int>(minAbsLevel); --absLevel)
  {''','''  for (Int candidate = 0; candidate < 2; ++candidate)
  {
#pragma HLS UNROLL
    const Int absLevel = static_cast<Int>(maxAbsLevel) - candidate;
    if (absLevel < static_cast<Int>(minAbsLevel)) continue;''')
q=edit_once(q,'const Int     iScanPos      = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;',
            '#pragma HLS PIPELINE II=2\n      const Int iScanPos = (iCGScanPos << MLS_CG_SIZE) + iScanPosinCG;')
# The AXI adapter prefetches these two contiguous slices during forward
# transform. Each bank can now supply one price per cycle independently.
banks='const int gt[48], const int mag[12], '
for function in ['getICRateInt','getCodedLevelInt']:
    q=edit_once(q,function+'(const int rateTable[512],',function+'('+banks+'const int rateTable[512],')
    q=edit_once(q,function+'(rateTable,',function+'(gt, mag, rateTable,')
q=edit_once(q,'const int rateTable[512],\n                          CCoeffBuf',
            banks+'const int rateTable[512],\n                          CCoeffBuf')
q=q.replace('rateTable[base_greaterOneBits + ', 'gt[').replace('rateTable[base_levelAbsBits + ', 'mag[')
# Keep both trial costs in registers. Each cost RAM gets exactly one
# write per coefficient even when both level candidates improve the cost.
a=q.index('      costCoeff0[iScanPos] = errToDistCost')
b=q.index('    if (iCGScanPos != 0)',a)
body=q[a:b].replace('costCoeff0[iScanPos]', 'uncoded').replace('costCoeff[iScanPos]', 'coded').replace('costSig[iScanPos]', 'sig')
body=edit_once(body, 'uncoded = errToDistCost', 'int64_t coded, sig;\n      const int64_t uncoded = errToDistCost')
body=edit_once(body, 'deltaU[uiBlkPos]     =', '''costCoeff0[iScanPos] = uncoded;
      costCoeff[iScanPos] = coded;
      costSig[iScanPos] = sig;
      deltaU[uiBlkPos]     =''')
q=q[:a]+body+q[b:]
# SDH needs the two nonzero endpoints and only the sum's low bit.
# Every position outside those endpoints is zero. XOR of signed levels'
# low bits gives the same parity as adding them, including negatives.
a=q.index('    Int       cgAbsSum       = 0;', q.index('void signBitHidingHdqInt'))
b=q.index('    if (lastNZPosInCG >= 0 && lastCG == -1)',a)
q=q[:a]+'''    UInt parity = 0;
    sdh_bounds: for (Int n = 0; n < static_cast<Int>(groupSize); ++n)
    {
#pragma HLS PIPELINE II=1
      const TCoeff level = piQCoef[codingParameters.scan[n + subPos]];
      if (level != 0)
      {
        if (firstNZPosInCG == static_cast<Int>(groupSize)) firstNZPosInCG = n;
        lastNZPosInCG = n;
      }
      parity ^= static_cast<UInt>(level) & 1u;
    }

'''+q[b:]
q=edit_once(q,'static_cast<UInt>(cgAbsSum & 0x1)', 'parity')
# Keep the descending order and strict comparison in the model's cost scan.
q=edit_once(q,'''          const UInt blkPos = codingParameters.scan[n + subPos];''',
            '''#pragma HLS PIPELINE II=1
          const UInt blkPos = codingParameters.scan[n + subPos];''')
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
                       '''for (unsigned x=0;x<clipW;x++) {
#pragma HLS PIPELINE II=1
      dstRow[x]=srcRow[x];
    }''')
# The eight ordered thresholds let us count comparisons in parallel. Equality
# belongs to the higher bin, including both ends of the 32-bin ring.
a=s.index('  const uint32_t scaled = minor << 6;')
b=s.index('\n}',a)
s=s[:a]+'''  const uint32_t scaled = minor << 6;
  unsigned count=0;
  for (unsigned i=0;i<8;i++) {
#pragma HLS UNROLL
    count += scaled >= kAngleMid64[i] * major;
  }
  return count;'''+s[b:]
# Permit true histogram and strip dependencies. No false-dependence overrides.
for first,ii in [('const int32_t  e0  =',1), ('sumY += yRow[rx];',1),
                 ('const int32_t devY =',1), ('const uint32_t xm  =',4)]:
    s=edit_once(s,first,f'#pragma HLS PIPELINE II={ii}\n      '+first)
s=edit_once(s,'std::array<uint32_t, 32> rawHist{};', '''uint32_t rawHist[32]{};
#pragma HLS ARRAY_PARTITION variable=rawHist complete''')
# The CTU contains at most 4096 gradients with |dx|+|dy| <= 510.
# The sum in any bin fits 21 bits, and the smoothed peak fits 22.
s=edit_once(s,'uint64_t                 totalMag = 0u;', 'bool totalMag = false;')
s=edit_once(s,'totalMag += mag;', 'totalMag = true;')
s=edit_once(s,'rawHist[modeToRingBin(angMode)] += mag;', '''const UInt bin = modeToRingBin(angMode);
      for (unsigned i=0; i<32; ++i) {
#pragma HLS UNROLL
        if (bin==i) rawHist[i] = (rawHist[i] + mag) & 0x1fffffu;
      }''')
s=edit_once(s,'std::array<uint32_t, 32> hist{};', '''uint32_t hist[32];
#pragma HLS ARRAY_PARTITION variable=hist complete''')
s=edit_once(s,'hist[b] = rawHist', '#pragma HLS UNROLL\n    hist[b] = rawHist')
# Four interleaved maxima. When merging the four lanes, restore the
# original scan's strict first-bin tie rule and ignore empty bins.
a=s.index('    int      bestIdx = -1;')
b=s.index('    return bestIdx;',a)
s=s[:a]+'''    uint32_t best[4] = {};
    int bins[4] = {-1,-1,-1,-1};
#pragma HLS ARRAY_PARTITION variable=best complete
#pragma HLS ARRAY_PARTITION variable=bins complete
    for (unsigned base=0; base<32; base+=4) {
#pragma HLS PIPELINE II=1
      for (unsigned j=0; j<4; ++j) {
#pragma HLS UNROLL
        unsigned b=base+j;
        if (!skip[b] && hist[b]>best[j]) {
          best[j]=hist[b] & 0x3fffffu;
          bins[j]=b;
        }
      }
    }
    int bestIdx=-1;
    uint32_t bestVal=0;
    for (int j=0; j<4; ++j) {
#pragma HLS UNROLL
      if (best[j]>bestVal || (best[j]==bestVal && bins[j]<bestIdx)) {
        bestIdx=bins[j];
        bestVal=best[j];
      }
    }
'''+s[b:]
for name in ['masked','usedBin']:
    decl='bool      masked[32]{};' if name=='masked' else 'bool usedBin[32]{};'
    s=edit_once(s,decl,decl+'\n#pragma HLS ARRAY_PARTITION variable='+name+' complete')
s=edit_once(s,'usedBin[i] =', '#pragma HLS UNROLL\n      usedBin[i] =')
s=edit_once(s,'bool used[35]{};', 'bool used[35]{};\n#pragma HLS ARRAY_PARTITION variable=used complete')
s=edit_once(s,'int32_t stripV[4]{};', '''int32_t stripV[4]{};
#pragma HLS ARRAY_PARTITION variable=stripH complete
#pragma HLS ARRAY_PARTITION variable=stripV complete''')
p.write_text(s)
