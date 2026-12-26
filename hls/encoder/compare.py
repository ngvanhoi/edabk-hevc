from pathlib import Path
from random import Random
from subprocess import run

import sys
sys.path.insert(0,'build/decoder')
import imageio_ffmpeg
rng=Random(311)
base=Path('build')
for w,h,qp in [(64,64,32),(66,66,22),(128,128,0),(128,128,51),(416,240,32),(512,256,27),(512,256,31),(1920,1080,37)]:
    src=base/'src.yuv'
    frames=2 if w==512 else 1
    src.write_bytes(rng.randbytes(w*h*3//2*frames))
    for tag,exe in [('ref',base/'ref22/bin/EncApp.exe'),('test',base/'hybrid.exe')]:
        args=[str(exe),'-c','../../../model-gen2.2/cfg/encoder_intra_main.cfg','--mode=fast','--ConformanceWindowMode=1',
              '-i',str(src),'-wdt',str(w),'-hgt',str(h),'-fr','30','-f',str(frames),'-q',str(qp),
              '-b',str(base/(tag+'.bin')),'-o',str(base/(tag+'.yuv'))]
        if w==512:
            args+=['--TileUniformSpacing=1','--NumTileColumnsMinus1=1',
                   '--NumTileRowsMinus1='+str(int(qp==31)),'--LFCrossTileBoundaryFlag=0']
        with (base/(tag+'.log')).open('w') as log:
            p=run(args,stdout=log,stderr=-2)
        if p.returncode:
            raise SystemExit((base/(tag+'.log')).read_text()[-800:])
    for suffix in ['.bin','.yuv']:
        a,b=[(base/(tag+suffix)).read_bytes() for tag in ('ref','test')]
        if not a or a!=b:
            raise SystemExit(f'Mismatch at {w}x{h} qp={qp} {suffix} byte '+str(next((i for i,(x,y) in enumerate(zip(a,b)) if x!=y),min(len(a),len(b)))))
    decoded=base/'decoded.yuv'
    run([imageio_ffmpeg.get_ffmpeg_exe(),'-v','error','-xerror','-y','-i',str(base/'test.bin'),
         '-pix_fmt','yuv420p','-f','rawvideo',str(decoded)],check=True)
    if decoded.read_bytes()!=(base/'test.yuv').read_bytes():
        raise SystemExit(f'Decode mismatch at {w}x{h}')
    print('PASS',w,h,qp,flush=True)
