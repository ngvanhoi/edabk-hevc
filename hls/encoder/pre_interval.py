"""Compare sequential top-level start intervals using the same system_rtl.py pre vectors."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re

from system_rtl import BASE, ROOT, cases, check_pin, tool, simulate, verilog, write_csv


def run(job):
    name, folder = job
    path = BASE/('interval_'+name)
    path.mkdir(exist_ok=True)
    vectors = (BASE/'pre/pre.vec').read_bytes()
    (path/'pre.vec').write_bytes(vectors+b'\n'+vectors)
    verilog(path, folder)
    tool(path,'xvlog','-sv',ROOT/'blocks/preanalysis/pre_tb.sv')
    tool(path,'xelab','pre_tb','-timescale','1ns/1ps','-s','pre')
    log = simulate(path,'pre','interval','INTERVAL')
    times = list(map(int,re.findall(r'PASS CTU\s+64 x\s+64 cycles\s+(\d+)',log)))
    gaps = list(map(int,re.findall(r'START_INTERVAL (\d+)',log)))
    if len(times)!=5 or times[0]!=times[-1] or len(gaps)!=4 or any(g<t for g,t in zip(gaps,times)):
        raise ValueError('missing or inconsistent start intervals')
    return [dict(version=name,case=k,cycles=t,interval=g) for k,t,g in zip(cases(),times,gaps)]


if __name__=='__main__':
    check_pin()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('legacy',type=Path,help='Saved preanalysis syn/verilog directory')
    jobs = [('before',parser.parse_args().legacy.resolve()),('after',ROOT/'hls_ctu/solution/syn/verilog')]
    with ThreadPoolExecutor(2) as pool:
        write_csv('pre_interval.csv',[r for rows in pool.map(run,jobs) for r in rows])
