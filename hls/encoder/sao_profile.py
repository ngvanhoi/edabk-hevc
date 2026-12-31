"""Run after synthesizing sao. --legacy accepts a saved baseline Verilog directory."""
import argparse
import re
from pathlib import Path

from system_cpu import check_pin, BASE, MODEL, ROOT, write_csv
from system_rtl import verilog, tool, simulate


def main():
    check_pin()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--legacy',type=Path)
    old=parser.parse_args().legacy
    name='sao_before' if old else 'sao_after'
    path=BASE/name
    path.mkdir(parents=True,exist_ok=True)
    tool(path,'g++','-O2','-std=c++17','-I',MODEL/'source/Lib',ROOT/'blocks/filters/test_sao.cpp',ROOT/'blocks/filters/sao.cpp',
         ROOT/'build/ref22/lib/libCommonLib.a','-o','test_sao.exe')
    tool(path,str(path/'test_sao.exe'))
    verilog(path,old.resolve() if old else ROOT/'hls_sao/solution/syn/verilog')
    wrapper=['-d','SAO_LEGACY'] if old else [ROOT/'blocks/filters/sao_window.sv']
    tool(path,'xvlog','-sv',*wrapper,ROOT/'blocks/filters/sao_tb.sv')
    tool(path,'xelab','sao_tb','-timescale','1ns/1ps','-s','sao_test')
    log=simulate(path,'sao_test',name, *(['LEGACY'] if old else []))
    rows=[]
    for line in re.findall(r'^SAO (.*)',log,re.M):
        k,w,h,kind,mask,reads,writes,cycles,extra=map(int,line.split())
        if k!=len(rows) or cycles<=0 or writes!=w*h or (old and reads-extra!=4356):
            raise ValueError(line)
        rows.append(dict(case=k,width=w,height=h,kind=kind,mask=mask,reads=reads,writes=writes,
                         cycles=cycles,extra_reads=extra))
    groups=[dict(kind=t,mask=m,cycles=c) for t,m,c in re.findall(r'^YUV (-?\d+) (\d+) (\d+)',log,re.M)]
    if 'PASS SAO 252' not in log or len(rows)!=252 or len(groups)!=24:
        raise ValueError('Incomplete replay')
    write_csv(name+'.csv',rows)
    write_csv(name+'_yuv.csv',groups)


if __name__=='__main__':
    main()
