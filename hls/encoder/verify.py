"""Run from rtl-fpga/hls/encoder in a Vivado + Vitis 2024.2 shell."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

parser=argparse.ArgumentParser()
parser.add_argument('--hls',action='store_true',help='Rebuild all HLS kernels')
parser.add_argument('--rtl',action='store_true',help='Run XSim using existing or rebuilt RTL')
parser.add_argument('--synth',action='store_true',help='Synthesize the direct TU pipeline after RTL tests')
args=parser.parse_args()
os.chdir(Path(__file__).resolve().parent)
def run(*cmd, **kwargs):
    print('Running',*cmd,flush=True)
    subprocess.run(list(map(str,cmd)),check=True,**kwargs)

py=sys.executable
if not Path('../../../model-gen2.2').exists():
    run('git','-C','../../../model','worktree','add','--detach','../model-gen2.2','7400f1b9630764537bb9052fdecd59f617ce21b7')
run(py,'stage.py')
run('g++','-std=c++17','-O2','-Ibuild/lib','-Ibuild/lib/CommonLib',
    'test_rice.cpp','-o','build/test_rice.exe')
run('build/test_rice.exe')
run('g++','-std=c++17','-O2','-I../../../model-gen2.2/source/Lib',
    'blocks/decision/test_cu_search.cpp','blocks/decision/cu_search.cpp','-o','build/test_cu_search.exe')
run('build/test_cu_search.exe')
run('cmake','-S','../../../model-gen2.2','-B','build/ref22','-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=OFF')
run('cmake','--build','build/ref22','-j4')
for name,units in [('test',['blocks/filters/sao.cpp']),('test_pre',['blocks/preanalysis/gradient.cpp','blocks/preanalysis/score.cpp'])]:
    run('g++','-std=c++17','-O2','-I../../../model-gen2.2/source/Lib','-Ibuild/lib',('blocks/preanalysis/test_pre.cpp' if name=='test_pre' else 'test.cpp'),
        *units,'build/ref22/lib/libEncoderLib.a','build/ref22/lib/libCommonLib.a','-o','build/'+name+'.exe')
    run('build/'+name+'.exe')
run('gcc','-std=c11','-Wall','-Werror','blocks/dma/test_driver.c','-o','build/test_driver.exe')
run('build/test_driver.exe')
run('gcc','-std=c11','-Wall','-Werror','blocks/dma/test_frame.c','-o','build/test_frame.exe')
run('build/test_frame.exe')
run(py,'host.py')
for source,obj in [('blocks/preanalysis/preanalysis.cpp','pre_top'),('build/lib/EncoderLib/IntraPreAnalysis.cpp','pre_class')]:
    run('g++','-std=c++17','-O2','-DNDEBUG','-Ibuild/lib','-DIntraPreAnalysis=StagedPreAnalysis',
        '-DIntraPredictionScratch=StagedScratch','-c',source,'-o','build/'+obj+'.o')
run('g++','-std=c++17','-O2','-I../../../model-gen2.2/source/Lib','test_fast.cpp',
    'build/parallel.o','build/pre_top.o','build/pre_class.o',
    'build/ref22/lib/libEncoderLib.a','build/ref22/lib/libCommonLib.a','-o','build/test_fast.exe')
run('build/test_fast.exe')
run(py,'compare.py')
if args.hls:
    vitis=shutil.which('vitis-run.bat') or 'vitis-run'
    run(vitis,'--mode','hls','--tcl','run.tcl',cwd='../intra')
    for name in ('preanalysis','gradient','score','references','shortlist','decide','partition',
                 'parallel_quant','reconstruct','deblock','sao','transfer','cu_search'):
        run(vitis,'--mode','hls','--tcl','run.tcl',env=dict(os.environ,HEVC_TOP=name))
if args.rtl or args.synth:
    run(py,'pre_rtl.py')
    run(py,'filter_rtl.py')
    run(py,'dma_rtl.py')
    run(py,'quant_rtl.py')
    run(py,'rtl.py','--legacy')
    run(py,'rtl.py')
    run(py,'host.py','--trace')
    run(py,'cabac.py')
    run(py,'cabac.py','--joint')
    if not os.getenv('HEVC_RACE'):
        run(py,'profile_cycles.py')
if args.synth:
    run(shutil.which('vivado.bat') or 'vivado','-mode','batch','-nojournal','-nolog','-source','tu.tcl')
