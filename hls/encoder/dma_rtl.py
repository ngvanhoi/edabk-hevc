from pathlib import Path
import shutil
from subprocess import run
b=Path('build')
v=Path('hls_transfer/solution/syn/verilog')
def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=b,check=True)
(b/'dma.f').write_text('\n'.join(str(p.resolve().as_posix()) for p in v.glob('*.v'))+'\n')
tool('xvlog','-f','dma.f')
tool('xvlog','-sv','../dma_tb.sv')
tool('xelab','dma_tb','-timescale','1ns/1ps','-s','dma')
tool('xsim','dma','-runall','-log','dma.log')
if 'PASS AXI' not in (b/'dma.log').read_text(): raise SystemExit('DDR test failed')
