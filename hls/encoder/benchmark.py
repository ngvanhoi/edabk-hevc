"""Measure paired CPU encodes and HM recon on the same 8 RaceHorses frames."""
import json
import math
import os
import statistics
import subprocess as sp
import time
from pathlib import Path
from golden import prepare, pins
from hmcheck import decode

def main():
    base=Path('build/bench')
    base.mkdir(exist_ok=True)
    n=416*240
    frames=8
    size=frames*n*3//2
    with open(os.environ['HEVC_RACE'],'rb') as f:
        src=f.read(size)
    if len(src)!=size:
        raise ValueError('need 8 frames of 416x240 yuv420p8')
    (base/'src.yuv').write_bytes(src)
    builds={v:prepare(v) for v in pins}
    def luma(buf):
        if len(buf)!=size:
            raise ValueError('unexpected frame count')
        return b''.join(buf[i:i+n] for i in range(0,size,n*3//2))
    results=[]
    for qp in (22,27,32,37):
        times={v:[] for v in pins}
        for i in range(6):
            for v in (list(pins) if i%2==0 else list(reversed(pins))):
                model,ref=builds[v]
                tag=f'v{v}_q{qp}'
                cmd=[ref/'bin/EncApp.exe','-c',model/'cfg/encoder_intra_main.cfg','--mode=fast',
                     '-i',base/'src.yuv','-wdt','416','-hgt','240','-fr','30','-f',str(frames),
                     '-q',str(qp),'-b',base/(tag+'.bin'),'-o',base/(tag+'.yuv')]
                begin=time.perf_counter()
                sp.run(cmd,check=True,stdout=sp.DEVNULL)
                if i:
                    times[v].append(time.perf_counter()-begin)
        for v in pins:
            tag=f'v{v}_q{qp}'
            decode(base,tag,os.environ['HEVC_HM'])
            recon=luma((base/(tag+'.yuv')).read_bytes())
            sse=sum((a-b)**2 for a,b in zip(luma(src),recon))
            result=dict(version=v,qp=qp,seconds=times[v],fps=frames/statistics.median(times[v]),
                        kbps=(base/(tag+'.bin')).stat().st_size*8*30/frames/1000,
                        psnr=10*math.log10(255**2*len(recon)/sse))
            results.append(result)
            print(result,flush=True)
    (base/'results.json').write_text(json.dumps(results,indent=2)+'\n')

if __name__=='__main__':
    main()
