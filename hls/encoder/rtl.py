from pathlib import Path
from subprocess import run
import shutil,sys
b=Path('build')
v=Path('../intra/work/solution/syn/verilog')
direct='--legacy' not in sys.argv
if not (v/'hevc_intra.v').exists():
    raise SystemExit('Synthesize ../intra first')
def tool(name,*args):
    run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=b,check=True)
run(['g++','-std=c++17','-I../../../model-gen2.2/source/Lib','vectors.cpp','build/ref22/lib/libCommonLib.a',
     '-o','build/vectors.exe'],check=True)
run(['build/vectors.exe']+(['direct'] if direct else []),check=True)
extra=[]
folders=[v]
if direct:
    folders.append(Path('hls_parallel_quant/solution/syn/verilog'))
    # Keep the existing TQ fork and inverse pipeline, substitute only its quantizer.
    src=Path('../../rtl/transform/hevc_tq_top.sv').read_text()
    assert src.count('hevc_quant_rdoq quant (')==1
    declaration='module hevc_tq_top #(parameter bit WIDE = 0) ('
    assert src.count(declaration)==1
    src=src.replace(declaration,'''module tq_parallel #(parameter bit WIDE = 0) (
    input logic [31:0] first_ctx,scan_data,group_data,price_data,
    output logic scan_en,group_en,price_en,
    output logic [9:0] scan_addr,
    output logic [5:0] group_addr,
    output logic [8:0] price_addr,''')
    src=src.replace('hevc_quant_rdoq quant (','''parallel_axis quant (
        .scan_en,.group_en,.price_en,.first_ctx,.scan_data,.group_data,.price_data,.scan_addr,.group_addr,.price_addr,.cfg_skip,''')
    src=src.replace('.cfg_component, .cfg_scan, .cfg_qp, .cfg_effective_qp,','.cfg_component, .cfg_scan, .cfg_effective_qp,')
    (b/'tq_parallel.sv').write_text(src)
    extra=['-d','DIRECT_PARALLEL','../parallel_axis.sv','tq_parallel.sv']
    if '--wide' in sys.argv:
        extra[2:2]=['-d','WIDE_TRANSFORM']
for folder in folders:
    for p in folder.glob('*.dat'):
        shutil.copy(p,b/p.name)
    (b/'sources.f').write_text('\n'.join(str(p.resolve().as_posix()) for p in folder.glob('*.v'))+'\n')
    tool('xvlog','-f','sources.f')
tool('xvlog','-sv','-i','../../../rtl/common','-i','../../../rtl/cabac',*extra,
     *sorted(p.resolve() for p in Path('../../rtl/transform').glob('*.sv')),'../intra_tq.sv','../tb.sv')
tool('xelab','tb','-timescale','1ns/1ps','-s','pipeline')
if direct and '--paired' in sys.argv:
    tool('xvlog','-sv','../tu_dispatch.sv','../pair_tb.sv')
    tool('xelab','pair_tb','-timescale','1ns/1ps','-s','paired')
tool('xsim','pipeline','-runall','-log','rtl.log')
if 'PASS 28' not in (b/'rtl.log').read_text():
    raise SystemExit('RTL checks failed')
shutil.copy(b/'rtl.log',b/('direct.log' if direct else 'legacy.log'))
