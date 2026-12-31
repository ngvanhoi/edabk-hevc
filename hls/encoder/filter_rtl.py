from pathlib import Path
from subprocess import run
import shutil
b=Path('build')
def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=b,check=True)
run(['g++','-std=c++17','-I../../../model-gen2.2/source/Lib','blocks/filters/filter_vectors.cpp',
     'build/ref22/lib/libCommonLib.a','-o','build/filter_vectors.exe'],check=True)
run(['build/filter_vectors.exe'],check=True)
for name in ('deblock','sao'):
    v=Path('hls_'+name+'/solution/syn/verilog')
    for p in v.glob('*.dat'): shutil.copy(p,b/p.name)
    (b/'filters.f').write_text('\n'.join(str(p.resolve().as_posix()) for p in v.glob('*.v'))+'\n')
    tool('xvlog','-f','filters.f')
tool('xvlog','-sv','../blocks/filters/sao_window.sv','../blocks/filters/filter_tb.sv')
tool('xelab','filter_tb','-timescale','1ns/1ps','-s','filters')
tool('xsim','filters','-runall','-log','filters.log')
if 'PASS 156 DBF and 24 SAO' not in (b/'filters.log').read_text(): raise SystemExit('Filters mismatch')
