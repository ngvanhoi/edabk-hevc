"""CPU reference + host kernels, two independent slices. Not a PL benchmark."""
import os
import random
import subprocess as sp
from pathlib import Path
from hmcheck import decode

base=Path('build/tiles')
base.mkdir(exist_ok=True)
for w,h,columns in [(66,66,1),(1280,720,2),(1920,1080,2),(3840,2160,2)]:
    label=f'{w}x{h}'
    (base/'src.yuv').write_bytes(random.Random(311).randbytes(w*h*3//2))
    for app,tag in [('ref22/bin/EncApp.exe','ref'),('hybrid.exe',label)]:
        sp.run([Path('build')/app,'-c','../../../model-gen2.2/cfg/encoder_intra_main.cfg','--mode=fast',
                '--ConformanceWindowMode=1','--TileUniformSpacing=1','--LFCrossTileBoundaryFlag=0',
                '--NumTileColumnsMinus1='+str(columns-1),'--SliceMode=3','--SliceArgument=1',
                '-i',base/'src.yuv','-wdt',str(w),'-hgt',str(h),'-fr','60','-f','1','-q','32',
                '-b',base/(tag+'.bin'),'-o',base/(tag+'.yuv')],check=True)
    for suffix in ('.bin','.yuv'):
        output=(base/(label+suffix)).read_bytes()
        if not output or output!=(base/('ref'+suffix)).read_bytes():
            raise RuntimeError('host mismatch '+label+suffix)
    decode(base,label,os.environ['HEVC_HM'])
    print('PASS tiles',label,columns,(base/(label+'.bin')).stat().st_size,flush=True)
