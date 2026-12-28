"""Time the pinned fast encoder separately from its counter and timer builds."""
import csv
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import time
from hmcheck import decode

ROOT = Path(__file__).resolve().parent
MODEL = (ROOT/'../../../model-gen2.2').resolve()
BASE = ROOT/'build/system'
REV = '7400f1b9630764537bb9052fdecd59f617ce21b7'
SCOPES = {
    'EncoderLib/CtuStreamPipeline': ['encodeFrame','runStage1Intra','runStage2Deblocking',
                                    'runStage3SaoDecisionAndCabac','runStage4SaoRecon'],
    'EncoderLib/IntraPreAnalysis': ['runCtuPreAnalysis'],
    'EncoderLib/IntraRdoSearch': ['selectLumaRoughModesTopK','intraCodingTuBlock',
                                 'estIntraPredLuma','estIntraPredChroma'],
    'CommonLib/TrQuant': ['forwardBlockFixedPoint','inverseBlock'],
    'CommonLib/FixedPointQuant': ['quantIntParallelRdoq','quantIntRdoq'],
    'EncoderLib/StaticRateEstimator': ['estimateIntraSubtreeFracBits','estimateIntraCuFracBits',
                                       'estimateIntraChromaBlockFracBits'],
    'EncoderLib/EncSlice': ['encodeSingleCtu'],
}


def check_pin():
    def git(*args):
        return subprocess.check_output(['git','-C',MODEL,*args], text=True).strip()
    if git('rev-parse','HEAD') != REV or git('status','--porcelain','--','source','cfg','CMakeLists.txt'):
        raise RuntimeError('Expected a clean model-gen2.2 at '+REV)


def build():
    # No edits to the reference. Instrument a disposable copy in the ignored build tree.
    src = BASE/'src'
    shutil.copytree(MODEL/'source',src/'source',dirs_exist_ok=True)
    shutil.copyfile(MODEL/'CMakeLists.txt',src/'CMakeLists.txt')
    names = [name for group in SCOPES.values() for name in group]
    header = (ROOT/'system_timer.h').read_text().replace('/*NAMES*/', ','.join(f'"{n}"' for n in names))
    (src/'source/Lib/CommonLib/system_timer.h').write_text(header)
    for unit, funcs in SCOPES.items():
        path = src/'source/Lib'/(unit+'.cpp')
        code = path.read_text()
        for name in funcs:
            pattern = rf'^\w+(?:::\w+)* +(?:\w+::)?{name}\([^;{{]*\)\s*(?:const\s*)?\{{'
            code, count = re.subn(pattern, lambda m: m[0]+f'\n  ProfScope profScope({names.index(name)});',
                                  code, flags=re.M)
            if count != 1:
                raise RuntimeError(name)
        path.write_text('#include "CommonLib/system_timer.h"\n'+code)
    for source,folder,flag in [(MODEL,ROOT/'build/ref22','OFF'),(MODEL,BASE/'count','ON'),(src,BASE/'timer','ON')]:
        subprocess.run(['cmake','-S',source,'-B',folder,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
                        '-DBUILD_TESTING=OFF','-DEDABK_ENABLE_BENCH_COUNTERS='+flag],check=True)
        subprocess.run(['cmake','--build',folder,'--target','EncApp','-j6'],check=True)


def write_csv(name, rows):
    with (BASE/name).open('w',newline='') as f:
        w = csv.DictWriter(f,fieldnames=rows[0],lineterminator='\n')
        w.writeheader()
        w.writerows(rows)


def profile():
    runs,stats,stages,ctus = [],[],[],[]
    cases = [(416,240,8,1,q) for q in (22,27,32,37)] + [(832,480,4,t,32) for t in (1,2)]
    for w,h,frames,tiles,qp in cases:
        case = f'{w}x{h}_t{tiles}_q{qp}'
        path = BASE/case
        path.mkdir(exist_ok=True)
        clip = Path(os.environ['HEVC_RACE']).with_name(f'RaceHorses_{w}x{h}_30.yuv')
        def encode(kind):
            exe = (ROOT/'build/ref22' if kind=='release' else BASE/kind)/'bin/EncApp.exe'
            cmd = [exe,'-c',MODEL/'cfg/encoder_intra_main.cfg','--mode=fast','-i',clip,
                   '-wdt',str(w),'-hgt',str(h),'-fr','30','-f',str(frames),'-q',str(qp),
                   '-b',kind+'.bin','-o',kind+'.yuv']
            if tiles==2:
                cmd += ['--TileUniformSpacing=1','--NumTileColumnsMinus1=1','--LFCrossTileBoundaryFlag=0',
                        '--SliceMode=3','--SliceArgument=1']
            begin=time.perf_counter()
            result=subprocess.run(cmd,cwd=path,capture_output=True,text=True,check=True)
            return time.perf_counter()-begin,result.stdout
        encode('release')
        seconds = [encode('release')[0] for _ in range(3)]
        _,counters = encode('count')
        duration,_ = encode('timer')
        for ext in ['bin','yuv']:
            files = [(path/(name+'.'+ext)).read_bytes() for name in ('release','count','timer')]
            if not files[0] or len(set(files))!=1:
                raise ValueError(case+' different '+ext)
        if os.environ.get('HEVC_HM'):
            decode(path,'release',os.environ['HEVC_HM'])
        summary, = [s for s in counters.splitlines() if s.startswith('BenchStats:')]
        fields = dict(item.split('=') for item in summary.split()[1:])
        stats.append(dict(case=case,**fields))
        with (path/'ctu.csv').open() as f:
            records=list(csv.DictReader(f))
        if (len(records)!=int(fields['CTUs']) or
            sum(int(r['tu']) for r in records)!=int(fields['TU_calls'])):
            raise ValueError('CTU counters mismatch')
        ctus.extend(dict(case=case,**r) for r in records)
        with (path/'stages.csv').open() as f:
            records=list(csv.DictReader(f))
        total=sum(int(r['exclusive_ns']) for r in records)
        frame, = [r for r in records if r['function']=='encodeFrame']
        if int(frame['calls'])!=frames or total!=int(frame['inclusive_ns']):
            raise ValueError('Nested timer mismatch')
        for r in records:
            stages.append(dict(case=case,**r,pct=round(100*int(r['exclusive_ns'])/total,3)))
        elapsed=statistics.median(seconds)
        runs.append(dict(case=case,frames=frames,release_s=round(elapsed,5),fps=round(frames/elapsed,3),
                         timer_s=round(duration,5),**{f'run{i+1}_s':round(v,5) for i,v in enumerate(seconds)}))
        print(case,runs[-1],flush=True)
    for name,rows in [('runtime',runs),('workload',stats),('stages',stages),('ctu',ctus)]:
        write_csv(name+'.csv',rows)


if __name__=='__main__':
    check_pin()
    BASE.mkdir(parents=True,exist_ok=True)
    build()
    profile()
