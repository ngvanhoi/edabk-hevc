"""M2.1. Compare CTU boundary RAM against a pinned model, then replay through HM."""
import argparse
import os
from pathlib import Path
from random import Random
import re
import subprocess

from system_cpu import BASE, ROOT, MODEL, check_pin, decode, write_csv
from system_rtl import tool, simulate

WORK = BASE/'ctu_refs'
REF = ROOT/'build/ref22'
CASES = [(64,64,0,1), (128,128,32,2), (72,136,51,1),
         (416,240,22,1), (416,240,32,2), (416,240,37,1),
         (832,480,32,1), (1920,1080,32,1)]
# Pure buffer tests, including single-pixel chroma tails. These are not
# claimed as supported coded picture sizes of the encoder.
EDGES = [(66,70,None,1), (4096,66,None,1), (2,4096,None,1), (2,2,None,1)]


def build(work=WORK, extra=(), adapt_search=None):
    lib = MODEL/'source/Lib'
    subprocess.run(['cmake','-S',MODEL,'-B',REF,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
                    '-DBUILD_TESTING=OFF','-DEDABK_ENABLE_BENCH_COUNTERS=OFF'],check=True)
    subprocess.run(['cmake','--build',REF,'--target','EncApp','-j6'],check=True)
    # Hooks are outside the loops that copy the neighbour samples. Never edit MODEL.
    for unit,anchor,probe in [
        ('IntraRdoSearch', '\n  }\n}\n\nPelBuf IntraRdoSearch::targetRecSubBuf',
         '\n    ctu_trace::border(canvas,c,ctuOrig.x,ctuOrig.y,pic.picWidth,pic.picHeight);'),
        ('CtuStreamPipeline','\n    if (ctx.cy > 0u && (ctx.cx + 1u) < m_widthInCtus && compW ==',
         '\n    ctu_trace::pixels(preDbf,compW,compH);')]:
        code = (lib/'EncoderLib'/(unit+'.cpp')).read_text()
        if code.count(anchor)!=1:
            raise ValueError('Check trace anchor '+unit)
        if unit=='IntraRdoSearch' and adapt_search:
            code=adapt_search(code)
        (work/(unit+'.cpp')).write_text('#include "blocks/reconstruction/ctu_refs_trace.h"\n'+code.replace(anchor,probe+anchor))
    objects = REF/'source/App/EncApp/CMakeFiles/EncApp.dir'
    tool(work,'g++','-std=gnu++17','-O3','-DNDEBUG','-I',ROOT,'-I',lib,
         '-I',lib/'EncoderLib','-I',lib/'CommonLib','CtuStreamPipeline.cpp','IntraRdoSearch.cpp',
         *extra,*sorted(objects.glob('*.cpp.obj')),REF/'lib/libEncoderLib.a',REF/'lib/libCommonLib.a',
         '-o','trace.exe')


def encode(path,case,tag,work=WORK):
    w,h,qp,frames = case
    env = os.environ.copy()
    env.pop('EDABK_REF_REPLAY',None)
    if tag=='replay':
        env['EDABK_REF_REPLAY']='1'
    exe = REF/'bin/EncApp.exe' if tag=='release' else work/'trace.exe'
    with (path/(tag+'.log')).open('w') as log:
        subprocess.run([exe,'-c',MODEL/'cfg/encoder_intra_main.cfg','--mode=fast','-i','src.yuv',
                        '-wdt',str(w),'-hgt',str(h),'-fr','30','-f',str(frames),'-q',str(qp),
                        '-b',tag+'.bin','-o',tag+'.yuv'],env=env,cwd=path,check=True,
                       stdout=log,stderr=subprocess.STDOUT)
    if tag!='release':
        for ext in ('.bin','.yuv'):
            actual = (path/(tag+ext)).read_bytes()
            if not actual or actual!=(path/('release'+ext)).read_bytes():
                raise ValueError('Mismatch '+str(path)+' '+tag+ext)


def folder(case):
    w,h,q,_ = case
    return WORK/f'{w}x{h}_q{q}'


def capture():
    build()
    for case in CASES:
        w,h,_,frames = case
        path = folder(case)
        path.mkdir(exist_ok=True)
        length = w*h*3//2*frames
        if w in (416,832):
            clip = Path(os.environ['HEVC_RACE']).with_name(f'RaceHorses_{w}x{h}_30.yuv')
            with clip.open('rb') as f:
                pixels = f.read(length)
        else:
            pixels = Random(311).randbytes(length)
        if len(pixels)!=length:
            raise ValueError('Short YUV input')
        (path/'src.yuv').write_bytes(pixels)
        (path/'model.vec').unlink(missing_ok=True)
        encode(path,case,'release')
        encode(path,case,'capture')
        print('Captured',case,(path/'model.vec').stat().st_size,flush=True)


def edges(f,w,h):
    """A second oracle: use the full unfiltered frame, without line memories."""
    rng = Random(311+w+h)
    planes = [rng.randbytes(w*h//(s*s)) for s in (1,2,2)]
    print(w,h,file=f)
    for y in range(0,h,64):
        for x in range(0,w,64):
            cw,ch = min(64,w-x),min(64,h-y)
            print(x,y,cw,ch,file=f)
            for data,s in zip(planes,(1,2,2)):
                n,stride = 64//s,w//s
                p = (y//s)*stride+x//s
                for i in range(2*n+1):
                    top = data[p-stride+i-1] if y and (i or x) and x//s+i<=stride else 0
                    left = data[p+stride*(i-1)-1] if x and (i or y) and i<=ch//s else 0
                    print(f'{left:02x}{top:02x}',file=f)
            for data,s in zip(planes,(1,2,2)):
                for row in range(y//s,(y+ch)//s):
                    start = row*(w//s)+x//s
                    line = data[start:start+cw//s]
                    for i in range(0,len(line),4):
                        # Poison unused bytes to catch bad end-of-row selects.
                        print(line[i:i+4].ljust(4,b'\xa5')[::-1].hex(),file=f)


def vectors():
    frames = []
    with (WORK/'vectors.vec').open('w',newline='\n') as f:
        print(sum(c[3] for c in CASES+EDGES),file=f)
        for case in CASES+EDGES:
            w,h,qp,count = case
            if qp is None:
                edges(f,w,h)
            else:
                f.write((folder(case)/'model.vec').read_text())
            frames.extend([case]*count)
    return frames


def simulate_all(frames):
    tool(WORK,'xvlog','-sv',ROOT/'blocks/reconstruction/ctu_refs.sv',ROOT/'blocks/reconstruction/ctu_refs_tb.sv')
    tool(WORK,'xelab','ctu_refs_tb','-timescale','1ns/1ps','-s','refs')
    rows,summary = [],[]
    outputs = None
    for mode in ('open','stress'):
        target = WORK/'refs.out'
        target.unlink(missing_ok=True)
        log = simulate(WORK,'refs',mode,*(['STRESS'] if mode=='stress' else []))
        if 'PASS protocol faults and resets' not in log or 'Fatal:' in log:
            raise ValueError('Check '+mode+'.log')
        stats, = re.findall(r'PASS refs ctus=(\d+) refs=(\d+) rec=(\d+) retries=(\d+) waits=(\d+)',log)
        count,refs,rec,retries,waits = map(int,stats)
        if mode=='stress' and (retries==0 or waits<512):
            raise ValueError('Missing stalls or retries')
        events = iter(re.findall(r'^CTU (.*)$',log,re.M))
        times = re.findall(r'^FRAME (\d+) (\d+)',log,re.M)
        if len(times)!=len(frames):
            raise ValueError('Bad frame count')
        k=sent=rollbacks=blocked=prev=0
        for frame,(w,h,qp,_) in enumerate(frames):
            total_cycles=0
            for y in range(0,h,64):
                for x in range(0,w,64):
                    index,ax,ay,cw,ch,words,cycles,gap,stall = map(int,next(events).split())
                    expected = ((cw+3)//4)*ch + ((cw//2+3)//4)*ch
                    retry = int(mode=='stress' and (k%3==0 or (x==64 and y==64)))
                    if ((index,ax,ay,cw,ch,words)!=(k,x,y,min(w-x,64),min(h-y,64),expected)
                            or gap!=(prev+3 if x or y else 0)
                            or (mode=='open' and (cycles!=259+words+1+128 or stall))):
                        raise ValueError((index,ax,ay,cw,ch,words,cycles,gap,stall))
                    rows.append(dict(mode=mode,frame=frame,width=w,height=h,qp=qp,
                                     x=x,y=y,w=cw,h=ch,words=words,cycles=cycles,
                                     start_interval=gap or '',retry=retry,ref_wait=stall))
                    k+=1
                    sent+=words*(1+retry)
                    rollbacks+=retry
                    blocked+=stall
                    prev=cycles
                    total_cycles+=gap
            if tuple(map(int,times[frame]))!=(frame,total_cycles+prev+1):
                raise ValueError('Frame duration mismatch')
        if (next(events,None) is not None or (k,(k+rollbacks)*259,sent,rollbacks,blocked)
                !=(count,refs,rec,retries,waits)):
            raise ValueError('Bad counters')
        summary.append(dict(mode=mode,frames=len(frames),ctus=count,ref_words=refs,
                            rec_words=rec,retries=retries,stalls=waits))
        samples = target.read_text().split()
        if len(samples)!=259*k or (outputs is not None and samples!=outputs):
            raise ValueError('Missing or different reference data')
        outputs = samples
    return outputs,rows,summary


def main():
    check_pin()
    WORK.mkdir(parents=True,exist_ok=True)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reuse-capture',action='store_true',help='Reuse unchanged model.vec files')
    args=parser.parse_args()
    if not args.reuse_capture:
        capture()
    frames=vectors()
    samples,rows,summary=simulate_all(frames)
    offset=0
    for case in CASES:
        w,h,_,count=case
        size=259*((w+63)//64)*((h+63)//64)*count
        path=folder(case)
        (path/'rtl.refs').write_text('\n'.join(samples[offset:offset+size])+'\n')
        offset+=size
        encode(path,case,'replay')
        if os.getenv('HEVC_HM'):
            decode(path,'replay',os.environ['HEVC_HM'])
        print('PASS replay',case,flush=True)
    write_csv('ctu_refs.csv',rows)
    write_csv('ctu_refs_summary.csv',summary)
    print('PASS',summary)


if __name__=='__main__':
    main()
