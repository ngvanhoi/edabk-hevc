"""Replay the hybrid encoder's final CTU commands through cabac_tile_top in XSim."""
import os,shutil,sys
joint="--joint" in sys.argv
paired="--paired" in sys.argv
pipe="--pipe" in sys.argv
if (pipe or paired) and (not joint or (paired and pipe)):
    raise SystemExit('Use --joint with either --paired or --pipe')
from pathlib import Path
from subprocess import run
from hmcheck import decode
real=os.getenv('HEVC_RACE')
base=Path('build/cabac_race' if real else 'build/cabac')
base.mkdir(parents=True,exist_ok=True)
rtl=Path('../../rtl').resolve()
sim=Path('../../sim/rtl').resolve()
def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=base,check=True)
units=['bac_core','cabac_tile_top','cabac_syntax','cabac_ctu','cabac_coeff','cabac_bins']
tool('xvlog','-sv','-i',rtl/'common','-i',rtl/'cabac','-i',sim,
     *[rtl/'cabac'/(n+'.sv') for n in units],sim/'tb_cabac.sv')
tool('xelab','tb_cabac','-timescale','1ns/1ps','-s','entropy')
cases=[(64,64)] if joint else [(128,128),(416,240)]
if real and not joint:
    cases.append((1920,1080))
for w,h in cases:
    if real:
        sys.path.insert(0,'build/decoder')
        import imageio_ffmpeg
        run([imageio_ffmpeg.get_ffmpeg_exe(),'-v','error','-y','-f','rawvideo','-pix_fmt','yuv420p',
             '-s','416x240','-i',real,'-vf',f'scale={w}:{h}:flags=bicubic','-frames:v','1',str(base/'src.yuv')],check=True)
    else:
        pixels=bytes(((x*7+y*5)^((x//16+y//11)*37))&255 for y in range(h) for x in range(w))
        (base/'src.yuv').write_bytes(pixels+bytes((i*3+(i//(w//2))*11)&255 for i in range(w*h//2)))
    def encode(tag,exe,replay=False):
        env=dict(os.environ,EDABK_TRACE_QP='32')
        env.pop('EDABK_CABAC_REPLAY',None)
        if replay: env['EDABK_CABAC_REPLAY']='1'
        if joint and tag=='capture': env['EDABK_HW_CAPTURE']='1'
        if joint and replay: env['EDABK_HW_REPLAY']='1'
        run([str((base/exe).resolve()),'-c',str(Path('../../../model-gen2.2/cfg/encoder_intra_main.cfg').resolve()),'--mode=fast',
             '-i','src.yuv','-wdt',str(w),'-hgt',str(h),'-fr','30','-f','1','-q','32',
             '-b',tag+'.bin','-o',tag+'.yuv'],cwd=base,env=env,check=True)
    encode('main','../ref22/bin/EncApp.exe')
    encode('capture','../trace.exe')
    if not (base/'cabac.commands').stat().st_size: raise RuntimeError('No commands')
    if joint:
        with (base/'tu.vec').open() as f:
            count=sum(line.startswith('TU ') for line in f)
        if count==0: raise RuntimeError('Missing trials')
        print('Captured',count,'TU trials',flush=True)
        Path('build/tu.vec').write_text(str(count)+'\n'+(base/'tu.vec').read_text())
        if paired or pipe:
            shutil.copy(base/'tu.pairs','build/tu.pairs')
        snapshot,log=('paired','paired.log') if paired else ('pipeline','trials.log')
        if pipe:
            snapshot,log='pipetu','pipetu.log'
        run([shutil.which('xsim.bat') or 'xsim',snapshot,'-runall','-testplusarg','TRIALS',
             '-log',log],cwd='build',check=True)
        if f'PASS {count} Intra' not in (Path('build')/log).read_text():
            raise RuntimeError('TU mismatch')
        shutil.copy('build/trial.out',base/'trial.out')
    tool('xsim','entropy' ,'-runall','-testplusarg','REPLAY','-log','cabac.log')
    if 'PASS CABAC' not in (base/'cabac.log').read_text(): raise RuntimeError('CABAC failed')
    encode('replay','../trace.exe',True)
    for ext in ('.bin','.yuv'):
        data=[(base/(tag+ext)).read_bytes() for tag in ('main','capture','replay')]
        if not data[0] or len(set(data))!=1: raise RuntimeError('Replay mismatch '+ext)
    if os.getenv('HEVC_HM'):
        decode(base,'replay',os.environ['HEVC_HM'])
    for ext in ('.bin','.yuv'):
        shutil.copy(base/('replay'+ext),base/(f'replay_{w}x{h}'+ext))
    print('PASS CABAC replay',w,h,flush=True)
