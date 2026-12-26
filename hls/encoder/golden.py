"""Export all-intra vectors from isolated, pinned C++ builds. Run from hls/encoder."""
import argparse
import hashlib
import json
import os
import random
import struct
import subprocess as sp
import sys
from pathlib import Path

pins = {'21': ('gen2.1-rmd-opt','8ccc66ea5db0b286ca7bc8820baab14449f776cc'),
        '22': ('gen2.2-tq-opt','7400f1b9630764537bb9052fdecd59f617ce21b7')}
blocks = ('pre','rdo','tq','cu','filter','cabac')

def run(*cmd, **kw):
    sp.run(list(map(str,cmd)),check=True,**kw)

def prepare(version):
    sha=pins[version][1]
    model=Path('../../../model-gen2.'+version[-1])
    if not model.exists():
        run('git','-C','../../../model','worktree','add','--detach','../'+model.name,sha)
    def git(*args):
        return sp.check_output(['git','-C',model,*args],text=True).strip()
    if git('rev-parse','HEAD')!=sha or git('status','--porcelain'):
        raise RuntimeError('Expected clean '+sha)
    ref=Path('build/ref'+version)
    run('cmake','-S',model,'-B',ref,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=OFF')
    run('cmake','--build',ref,'-j4')
    return model,ref

def compile_trace(model,ref,version,base):
    lib=model/'source/Lib'
    objects=list((ref/'source/App/EncApp/CMakeFiles/EncApp.dir').glob('*.obj'))
    def patch(name,*edits):
        code=(lib/'EncoderLib'/name).read_text()
        for old,new in edits:
            if code.count(old)!=1:
                raise RuntimeError(f'{name} patch mismatch: {old}')
            code=code.replace(old,new)
        (base/name).write_text('#include "golden_trace.h"\n'+code)
        objects.append(base/name)
    patch('EncLib.cpp',('#include "BinEncoder.h"','#include "cabac_trace.h"'),
          ('BinEncoder              binEncoder;','CabacTraceEncoder        binEncoder;'))
    patch('CtuStreamPipeline.cpp',('filterDeblockSegment(dbfWorkBuf','golden::dbf(dbfWorkBuf'),
          ('SampleAdaptiveOffset::offsetSubBlock(','golden::sao('))
    call='m_pre.runCtuPreAnalysis(preCfg, orgY.buf, orgY.stride, m_scratch);'
    patch('FlatEncCu.cpp',
          (call,'golden::checkPlane(orgY,preCfg.clipW,preCfg.clipH);\n'+call+'''
      golden::pre(orgY,preCfg.clipW,preCfg.clipH,preCfg.qp,ctuRsAddr,m_pre.preAnalysisTable());'''),
          ('    bool splitWon = false;', '''    golden::Record node{{unsigned(ctuRsAddr),unsigned(f.cuArea.x),unsigned(f.cuArea.y),
        f.cuArea.width,unsigned(slice.sliceQp),unsigned(f.canSplit && !f.splitAborted)}};
    node.wide(f.bestFracBits); node.wide(f.bestDist); node.wide(f.bestCost);
    bool splitWon = false;'''),
          ('      const Area clipped = f.cuArea.clipTo(picWidth, picHeight);','''
      node.wide(f.canSplit && !f.splitAborted ? f.splitFracBits : 0);
      node.wide(f.canSplit && !f.splitAborted ? f.splitDist : 0);
      node.word(splitWon); node.wide(f.bestFracBits); node.wide(f.bestDist); node.wide(f.bestCost);
      node.emit(40);
      const Area clipped = f.cuArea.clipTo(picWidth, picHeight);'''))
    patch('IntraRdoSearch.cpp',
          ('  auto rankMode =','  int rankIndex=0;\n  auto rankMode ='),
          ('    updateCandList(mode, cost, UInt(k), outModes, candCostList);','''
    golden::Record r{{unsigned(puArea.x),unsigned(puArea.y),puArea.width,slot,
      unsigned(outMpm[0]),unsigned(outMpm[1]),unsigned(outMpm[2]),mode,unsigned(had),bits}};
    r.wide(cost); r.emit(rankIndex++<baseCount?20:21);
    updateCandList(mode, cost, UInt(k), outModes, candCostList);'''),
          ('      if (modeCost < bestPuCost)','''
      golden::Record r{{unsigned(puArea.x),unsigned(puArea.y),puArea.width,unsigned(candMode),unsigned(m_trialCu.qp)}};
      r.wide(modeFracBits); r.wide(modeDistY); r.wide(modeCost); r.word(modeCost<bestPuCost); r.emit(22);
      if (modeCost < bestPuCost)'''),
          ('    totalDistY += bestPuDistY;', '''
    golden::Record win{{unsigned(puArea.x),unsigned(puArea.y),puArea.width,unsigned(bestPuMode)}};
    win.wide(bestPuCost); win.emit(23);
    totalDistY += bestPuDistY;'''),
          ('  reconstructTuBlock(predBuf, resiBuf, recoBlk', '''
  golden::Record trace{{tuSize.width,unsigned(compID),unsigned(m_trialCu.qp),unsigned(cQP.Qp),
      unsigned(chMode),unsigned(useTransformSkip),unsigned(quantParams.qtCbfCtx),unsigned(uiAbsSum)}};
  for(unsigned y=0;y<tuSize.height;y++) for(unsigned x=0;x<tuSize.width;x++) {
      trace.word(origBlk.at(x,y)-predBuf.at(x,y)); trace.word(coefficients.at(x,y)); trace.word(resiBuf.at(x,y));
  }
  trace.emit(30);
  reconstructTuBlock(predBuf, resiBuf, recoBlk'''))
    run('g++','-std=c++17','-DNDEBUG','-O2','-DTRACE_'+version,'-I.','-I../../sim/golden',
        '-I'+str(lib),'-I'+str(lib/'EncoderLib'),*objects,ref/'lib/libEncoderLib.a',
        ref/'lib/libCommonLib.a','-o',base/'export.exe')

def digest(path):
    with path.open('rb') as f:
        h=hashlib.sha256()
        for data in iter(lambda:f.read(1048576),b''):
            h.update(data)
        return h.hexdigest()

def check(path,version):
    counts={}
    with path.open('rb') as f:
        if f.read(44)!=b'EV01'+pins[version][1].encode():
            raise ValueError('wrong SHA or version')
        while header:=f.read(8):
            t,n=struct.unpack('<II',header)
            if t//10!=blocks.index(path.stem)+1 or not n or n>100000000:
                raise ValueError('invalid record header')
            raw=f.read(n*4)
            if len(raw)!=n*4:
                raise ValueError('truncated record')
            v=memoryview(raw).cast('I')
            if t==10:
                _,w,h,qp,stride=v[:5]
                k=5+w*h
                if not (1<=w<=64 and 1<=h<=64 and stride>=w and n==k+4518+256*(version=='22')):
                    raise ValueError('bad CTU metadata')
                for i in range(k,k+4433,13):
                    if v[i]>1 or (not v[i] and any(v[i+1:i+13])):
                        raise ValueError('invalid PU payload')
                if max(v[k+4433:])>1:
                    raise ValueError('invalid split/TS flag')
            elif t==30:
                if v[0] not in (4,8,16,32) or n!=8+3*v[0]**2:
                    raise ValueError('bad TU')
            elif t==60 and n%2:
                raise ValueError('partial command')
            counts[t]=counts.get(t,0)+1
    return counts

def export(model,ref,version,base,w,h,qp,tiles):
    out=base/f'{w}x{h}-q{qp}-t{tiles}'
    out.mkdir(exist_ok=True)
    (out/'src.yuv').write_bytes(random.Random(311).randbytes(w*h*3//2))
    args=['-c',(model/'cfg/encoder_intra_main.cfg').resolve(),'--mode=fast','--ConformanceWindowMode=1',
          '-i','src.yuv','-wdt',w,'-hgt',h,'-fr',30,'-f',1,'-q',qp,'--TileUniformSpacing=1',
          '--NumTileColumnsMinus1='+str(tiles-1),'--LFCrossTileBoundaryFlag=0']
    def encode(exe,tag):
        run(exe.resolve(),*args,'-b',tag+'.bin','-o',tag+'.yuv',cwd=out,stdout=sp.DEVNULL,
            env=dict(os.environ,EDABK_TRACE_QP=str(qp)))
    encode(ref/'bin/EncApp.exe','ref')
    manifest=dict(tag=pins[version][0],sha=pins[version][1],width=w,height=h,qp=qp,tiles=tiles,
                  source=digest(out/'src.yuv'),stream=digest(out/'ref.bin'),recon=digest(out/'ref.yuv'))
    for rep in range(2):
        encode(base/'export.exe','traced')
        for ext in ('.bin','.yuv'):
            if digest(out/('ref'+ext))!=digest(out/('traced'+ext)):
                raise RuntimeError('probe changed model output')
        with (out/'cabac.vec').open('wb') as f:
            for t,name,fmt in [(60,'cabac.commands','<Q'),(61,'cabac.bytes','<I')]:
                payload=b''.join(struct.pack(fmt,int(x,16)) for x in (out/name).read_text().splitlines())
                f.write(struct.pack('<II',t,len(payload)//4)+payload)
        stats={}
        for name in blocks:
            path=out/(name+'.ev')
            raw=out/(name+'.vec')
            with path.open('wb') as dest,raw.open('rb') as src:
                dest.write(b'EV01'+pins[version][1].encode())
                for chunk in iter(lambda:src.read(1048576),b''):
                    dest.write(chunk)
            raw.unlink()
            stats[name]=dict(sha256=digest(path),records=check(path,version))
            if not stats[name]['records'] and name!='filter':
                raise ValueError('missing '+name)
        if rep and stats!=manifest['blocks']:
            raise ValueError('non-repeatable '+str([k for k in stats if stats[k]!=manifest['blocks'][k]]))
        manifest['blocks']=stats
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print('PASS',out,[s['records'] for s in stats.values()],flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--version',choices=pins,default='21')
    parser.add_argument('--full',action='store_true')
    args=parser.parse_args()
    if sys.byteorder!='little':
        parser.error('little-endian host required')
    version=args.version
    model,ref=prepare(version)
    base=Path('build/vectors'+version)
    base.mkdir(exist_ok=True)
    compile_trace(model,ref,version,base)
    cases=[(66,66,22,1),(128,128,32,1)]
    if args.full:
        cases.extend([(512,128,0,2),(768,128,37,3),(1024,128,51,4),(1920,1080,37,1)])
    for case in cases:
        export(model,ref,version,base,*case)
