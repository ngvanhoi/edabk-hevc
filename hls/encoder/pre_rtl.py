from pathlib import Path
from subprocess import run
import shutil
b=Path('build')
v=Path('hls_ctu/solution/syn/verilog')
def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=b,check=True)
run(['g++','-std=c++17','-I../../../model-gen2.2/source/Lib','blocks/preanalysis/pre_vectors.cpp','build/ref22/lib/libEncoderLib.a',
     'build/ref22/lib/libCommonLib.a','-o','build/pre_vectors.exe'],check=True)
run(['build/pre_vectors.exe'],check=True)
for p in v.glob('*.dat'): shutil.copy(p,b/p.name)
(b/'pre.f').write_text('\n'.join(str(p.resolve().as_posix()) for p in v.glob('*.v'))+'\n')
tool('xvlog','-f','pre.f')
tool('xvlog','-sv','../blocks/preanalysis/pre_tb.sv')
tool('xelab','pre_tb','-timescale','1ns/1ps','-s','pre')
tool('xsim','pre','-runall','-log','pre.log')
if (b/'pre.log').read_text().count('PASS CTU')!=4: raise SystemExit('Preanalysis mismatch')
