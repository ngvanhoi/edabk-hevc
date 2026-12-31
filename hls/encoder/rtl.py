from pathlib import Path
from subprocess import run
import shutil,sys
b=Path('build')
v=Path('../intra/work/solution/syn/verilog')
direct='--legacy' not in sys.argv
if '--pipe' in sys.argv and (not direct or '--wide' in sys.argv):
    raise SystemExit('The TU pipeline requires four-lane DirectParallel RDOQ')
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
     *sorted(p.resolve() for p in Path('../../rtl/transform').glob('*.sv')),'../intra_tq.sv','../blocks/tq/tb.sv')
tool('xelab','tb','-timescale','1ns/1ps','-s','pipeline')
if direct and '--paired' in sys.argv:
    tool('xvlog','-sv','../blocks/tq/tu_dispatch.sv','../blocks/tq/pair_tb.sv')
    tool('xelab','pair_tb','-timescale','1ns/1ps','-s','paired')
tool('xsim','pipeline','-runall','-log','rtl.log')
if 'PASS 28' not in (b/'rtl.log').read_text():
    raise SystemExit('RTL checks failed')
shutil.copy(b/'rtl.log',b/('direct.log' if direct else 'legacy.log'))
if direct and '--pipe' in sys.argv:
    tool('xvlog','-sv','-i','../blocks/tq','-d','TU_PIPE_TEST','../blocks/tq/tu_pipe.sv','../blocks/tq/tb.sv','../blocks/tq/pair_tb.sv')
    tool('xelab','pair_tb','-timescale','1ns/1ps','-s','pipetu')
    # Reorder the independent synthetic TUs so size, QP and DST can
    # change at a slot boundary. Exercise both directions of every pair.
    lines=iter((b/'tu.vec').read_text().splitlines())
    records=[]
    for _ in range(28):
        header=next(lines)
        s,mode,qp,total=map(int,header.split())
        n=1<<s
        count=1+512+n*n+n*n//16+2*n+1+n*n
        data=[next(lines) for i in range(count)]
        trial=[f'TU {header} {qp} 0 0 0 1 0 0 {int(s==2)}',*data]
        expected=[f'{n*n} {total}',*[' '.join(row.split()[1:]) for row in data[-n*n:]]]
        records.append((trial,expected))
    order=[k for i in range(14) for k in (i,27-i,27-i,i)]
    (b/'mixed.vec').write_text('56\n'+''.join('\n'.join(records[i][0])+'\n' for i in order))
    (b/'mixed.pairs').write_text('1\n0\n'*28)
    tool('xsim','pipetu','-runall','-testplusarg','MIXED','-log','mixed.log')
    if ('PASS 56 Intra' not in (b/'mixed.log').read_text() or
            (b/'mixed.out').read_text().splitlines()!=[row for i in order for row in records[i][1]]):
        raise SystemExit('Mixed pipeline or result order mismatch')
