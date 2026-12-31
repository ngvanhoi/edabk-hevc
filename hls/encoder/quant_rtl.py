"""Test generated Gen 2.2 quantizer and AXI wrapper independently of prediction."""
from pathlib import Path
import shutil
from subprocess import run

base = Path('build/quant_fast')
base.mkdir(parents=True,exist_ok=True)
run(['build/test_fast.exe',base/'quant.vec'],check=True)
rtl = Path('hls_parallel_quant/solution/syn/verilog')
for rom in rtl.glob('*.dat'):
    shutil.copy(rom,base/rom.name)
sources=sorted(rtl.glob('*.v'))
if not sources:
    raise RuntimeError('Synthesize parallel_quant first')
(base/'sources.f').write_text(''.join(f'{s.resolve().as_posix()}\n' for s in sources))

def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*args],check=True,cwd=base)

tool('xvlog','-f','sources.f')
tool('xvlog','-sv','../../parallel_axis.sv','../../blocks/tq/quant_fast_tb.sv')
tool('xelab','quant_fast_tb','-timescale','1ns/1ps','-s','qfast')
tool('xsim','qfast','-runall','-log','quant.log')
if 'PASS DirectParallel 624 blocks 212160 levels' not in (base/'quant.log').read_text():
    raise RuntimeError('DirectParallel mismatch')
