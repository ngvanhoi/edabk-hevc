"""M2.2. Capture actual CU alternatives, verify HLS decisions and replay RTL borders."""
import argparse
import os
import re
from statistics import mean
from pathlib import Path
from random import Random

import ctu_refs
import rmd
from system_cpu import BASE, ROOT, MODEL, check_pin, decode, write_csv
from system_rtl import tool, simulate, verilog

WORK=BASE/'cu_search'
SRC=ROOT/'blocks/decision'
CASES=[(64,64,32,1),(128,128,32,1),(416,240,32,1),(72,136,51,1),
       (64,64,0,1),(64,64,27,1),(128,128,22,1),(832,480,32,1)]


def instrument():
    code=(MODEL/'source/Lib/EncoderLib/FlatEncCu.cpp').read_text()
    def insert(anchor,probe,after=True):
        nonlocal code
        if code.count(anchor)!=1:
            raise ValueError('Check model anchor '+anchor)
        code=code.replace(anchor,anchor+'\n'+probe if after else probe+'\n'+anchor)

    insert('    const CPelBuf orgY    = m_ctuOrig.planeBuf(COMPONENT_Y);',
           '    rmd::begin(); search_trace::begin(m_ctuOrig,clipped,slice.sliceQp);')
    insert('  const auto&    cu        = trial.cu;',
           '  search_trace::candidate(m_tempRec[depth],cuArea,depth,partSize==SIZE_NxN,trial.fracBits);')
    insert('    CuStackFrame&  f = m_stack[d];',
           '    unsigned id=cu::slot(f.cuArea.x&63,f.cuArea.y&63,d);')
    insert('        checkIntraMode(pic, slice, ctuRsAddr, d, SIZE_2Nx2N, f, bestAllZero);',
           '''        if (skipCuSplitByEdge) search_trace::trace.flags[id]|=cu::EdgeStop;
        if (m_enableAllZeroEarlyStop && bestAllZero) search_trace::trace.flags[id]|=cu::ZeroStop;''')
    for split,field in [('false','bestFracBits'),('true','splitFracBits')]:
        site=f'addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, {split}, f.{field});'
        insert(site,'auto previousBits=f.'+field+';',False)
        insert(site,f'        search_trace::trace.syntax[id]|=(f.{field}-previousBits)<<{32 if split=="true" else 0};')
    insert('    if (d == 0u)\n    {\n      enforceCtuBinBudget', '''    search_trace::trace.tree[id]=cu::Visited | (splitWon ? cu::Split : 0)
       | (f.splitAborted ? cu::Aborted : 0)
       | (!splitWon && f.bestLeaves[0].partSize==SIZE_NxN ? cu::Quad : 0);''',False)
    insert('  if (estBins <= m_maxIntraBinsPerCtu)',
           '  search_trace::finish(rootFrame,m_bestRec[0],estBins,m_maxIntraBinsPerCtu);',False)
    code=code.replace('#include "FlatEncCu.h"','#include "FlatEncCu.h"\n#include "search_trace.h"')
    if code.count(rmd.PRE[0])!=1:
        raise ValueError('Check PreAnalysis anchor')
    (WORK/'FlatEncCu.cpp').write_text('#include "adapters.h"\n'+rmd.HEADER+code.replace(*rmd.PRE))
    ctu_refs.build(WORK,['-I',SRC,'-DEDABK_CU_TRACE','FlatEncCu.cpp',SRC/'cu_search.cpp',
                         rmd.neighbors(MODEL/'source/Lib',WORK),SRC/'shortlist.cpp',
                         ROOT/'blocks/dma/transfer.cpp',ROOT/'build/pre_top.o',ROOT/'build/pre_class.o'],
                   rmd.adapt)


def case_dir(case):
    w,h,q,_=case
    return WORK/f'{w}x{h}_q{q}'


def capture():
    instrument()
    for case in CASES:
        path=case_dir(case)
        path.mkdir(exist_ok=True)
        w,h,qp,_=case
        size=w*h*3//2
        if qp==32:
            sw,sh=(832,480) if w==832 else (416,240)
            clip=Path(os.environ['HEVC_RACE']).with_name(f'RaceHorses_{sw}x{sh}_30.yuv')
            with clip.open('rb') as f:
                data=f.read(sw*sh*3//2)
            pixels=b''.join(data[p+j*sw//s:p+j*sw//s+w//s]
                            for p,s in [(0,1),(sw*sh,2),(sw*sh*5//4,2)] for j in range(h//s))
        elif qp==27:
            pixels=bytes([128])*size
        else:
            pixels=Random(311).randbytes(size)
        if len(pixels)!=size:
            raise ValueError('Short input')
        (path/'src.yuv').write_bytes(pixels)
        for tag in ('release','capture'):
            ctu_refs.encode(path,case,tag,WORK)
        print('PASS capture',case,flush=True)


def rank(cases,live=False):
    """Replay actual PU requests through the standalone HLS RTL in order."""
    work=WORK/('live' if live else 'rank')
    work.mkdir(exist_ok=True)
    verilog(work,ROOT/'hls_shortlist/solution/syn/verilog')
    if live:
        if cases!=CASES[:1]:
            raise ValueError('Live PreAnalysis uses the 64x64 QP32 case')
        verilog(work,ROOT/'hls_ctu/solution/syn/verilog')
        (work/'src.yuv').write_bytes((case_dir(cases[0])/'src.yuv').read_bytes())
    tool(work,'xvlog','-sv',*(['-d','LIVE_PRE'] if live else []),SRC/'rmd_table.sv',SRC/'shortlist_tb.sv')
    tool(work,'xelab','shortlist_tb','-timescale','1ns/1ps','-s','rank')
    with (work/'rmd.vec').open('w',newline='\n') as f:
        for case in cases:
            path=case_dir(case)
            tables=iter((path/'table.vec').read_text().splitlines())
            requests=iter((path/'rmd.vec').read_text().splitlines())
            for row in (path/'workload.vec').read_text().splitlines():
                num=int(row.split()[2])
                print(num,file=f)
                for stream,n in [(tables,4774),(requests,num)]:
                    for _ in range(n):
                        print(next(stream),file=f)
            if next(tables,None) is not None or next(requests,None) is not None:
                raise ValueError('Extra RMD records')
    log=simulate(work,'rank','shortlist')
    stream=iter((work/'rtl.modes').read_text().splitlines())
    count=0
    for case in cases:
        path=case_dir(case)
        requests=(path/'rmd.vec').read_text().splitlines()
        count+=len(requests)
        dest=work/'checked' if live else path
        dest.mkdir(exist_ok=True)
        with (dest/'rtl.modes').open('w') as out, (dest/'rank.cycles').open('w') as cycles:
            for line in requests:
                *modes,ticks=next(stream).split()
                if modes!=line.split()[14:]:
                    raise ValueError('RMD output mismatch '+line)
                print(*modes,file=out)
                print(ticks,file=cycles)
    if next(stream,None) is not None or 'Fatal:' in log or f'PASS RMD {count}' not in log:
        raise ValueError('Invalid RMD trace')
    if live:
        if 'LIVE PRE ' not in log:
            raise ValueError('Missing PreAnalysis result')
        for name in ('rtl.modes','rank.cycles'):
            if (dest/name).read_bytes()!=(case_dir(cases[0])/name).read_bytes():
                raise ValueError('Live PreAnalysis mismatch')


def branch_counts(stream,ax,ay,controls,tree):
    """Partition TU calls by fate of the CU alternative, before bin repair."""
    totals=dict(kept=0,split_parent=0,rejected_child=0,other_pu=0)
    pending={(i,quad) for i,f in enumerate(controls) for quad in (0,1) if f&(4<<quad)}
    trials=len(pending)
    for _ in range(trials):
        x,y,lx,ly,depth,quad,n=map(int,next(stream).split())
        if (x,y)!=(ax,ay) or n<=0:
            raise ValueError('Invalid CU trial record')
        def slot(d):
            return (4**d-1)//3+((ly>>(6-d))<<d)+(lx>>(6-d))
        i=slot(depth)
        pending.remove((i,quad))
        if any(not tree[slot(d)]&2 for d in range(depth)):
            key='rejected_child'
        elif tree[i]&2:
            key='split_parent'
        elif bool(tree[i]&4)!=quad:
            key='other_pu'
        else:
            key='kept'
        totals[key]+=n
    return dict(trials=trials,**totals)


def prepare(work,case):
    w,h,qp,_=case
    records=[]
    src=case_dir(case)
    model=iter((src/'model.vec').read_text().splitlines())
    trials=iter((src/'search.vec').read_text().splitlines())
    load=iter((src/'workload.vec').read_text().splitlines())
    branches=iter((src/'branches.vec').read_text().splitlines())
    cycles=iter(map(int,(src/'rank.cycles').read_text().splitlines()))
    if next(model)!=f'{w} {h}':
        raise ValueError(case)
    with (work/'vectors.vec').open('w',newline='\n') as out:
        print(w,h,file=out)
        for y in range(0,h,64):
            for x in range(0,w,64):
                cw,ch=min(64,w-x),min(64,h-y)
                header=next(trials)
                ax,ay,tw,th,q,bins,limit,bits,ssd=map(int,header.split())
                if [ax,ay,tw,th,q]!=[x,y,cw,ch,qp] or list(map(int,next(model).split()))!=[x,y,cw,ch]:
                    raise ValueError('CTU order mismatch')
                print(header,file=out)
                for _ in range(259):
                    print(next(model),file=out)
                nodes=[next(trials) for _ in range(85)]
                for node in nodes:
                    print(node,file=out)
                for _ in range(1536*6):
                    print(next(trials),file=out)
                for _ in range(cw*ch*3//8):
                    print(next(model),file=out)
                controls,_,_,decisions=zip(*[list(map(lambda t:int(t,16),n.split())) for n in nodes])
                px,py,pu,late,t4,t8,t16,t32,ts=map(int,next(load).split())
                if (px,py)!=(x,y):
                    raise ValueError('Workload order')
                records.append(dict(width=w,height=h,qp=qp,x=x,y=y,bins=bins,limit=limit,
                                    pu=pu,late=late,tu4=t4,tu8=t8,tu16=t16,tu32=t32,ts=ts,
                                    rank_cycles=sum(next(cycles) for _ in range(pu)),
                                    repair=int(bins>limit),bits_q15=bits,ssd=ssd,
                                    **branch_counts(branches,x,y,controls,decisions),
                                    visited=sum(bool(d&1) for d in decisions),
                                    split=sum(bool(d&2) for d in decisions),
                                    nxn=sum(bool(d&4) for d in decisions),
                                    aborted=sum(bool(d&8) for d in decisions)))
    if any(next(it,None) is not None for it in (model,trials,load,cycles,branches)):
        raise ValueError('Trailing CTU data')
    return records


def compile_rtl():
    verilog(WORK,ROOT/'hls_cu_search/solution/syn/verilog')
    tool(WORK,'xvlog','-sv',ROOT/'blocks/reconstruction/ctu_refs.sv',SRC/'cu_commit.sv',SRC/'cu_commit_tb.sv')
    tool(WORK,'xelab','cu_commit_tb','-timescale','1ns/1ps','-s','commit')


def run(case,stress):
    rows=prepare(WORK,case)
    path=case_dir(case)
    mode='stall' if stress else 'open'
    for file in ['rtl.refs','rtl.pixels']:
        (WORK/file).unlink(missing_ok=True)
    log=simulate(WORK,'commit',path.name+'_'+mode,*(['STALL'] if stress else []))
    events=re.findall(r'^SEARCH (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)',log,re.M)
    if 'Fatal:' in log or len(events)!=len(rows) or f'PASS CU {len(rows)}' not in log:
        raise ValueError('Bad RTL trace '+path.name)
    for row,event in zip(rows,events):
        x,y,repair,compute,total,interval,waits=map(int,event)
        if (x,y,repair)!=(row['x'],row['y'],row['repair']) or not 0<compute<total:
            raise ValueError(event)
        row.update(mode=mode,compute=compute,total=total,start_interval=interval or '',waits=waits)
    for file in ['rtl.refs','rtl.pixels']:
        data=(WORK/file).read_bytes()
        if stress and data!=(path/file).read_bytes():
            raise ValueError('Mismatch under stalls')
        (path/file).write_bytes(data)
    if not stress:
        ctu_refs.encode(path,case,'replay',WORK)
        if os.getenv('HEVC_HM'):
            decode(path,'replay',os.environ['HEVC_HM'])
    return rows


if __name__=='__main__':
    check_pin()
    WORK.mkdir(parents=True,exist_ok=True)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reuse-capture',action='store_true')
    parser.add_argument('--capture-only',action='store_true')
    parser.add_argument('--smoke',action='store_true')
    parser.add_argument('--live-pre',action='store_true')
    args=parser.parse_args()
    if not args.reuse_capture:
        capture()
    if not args.capture_only:
        cases=CASES[:2] if args.smoke else CASES
        rank(cases)
        if args.live_pre:
            rank(CASES[:1],live=True)
        compile_rtl()
        all_rows=[]
        for case in cases:
            for stress in (False,True):
                rows=run(case,stress)
                all_rows.extend(rows)
                print('PASS',case,'stall',stress,'mean',mean(r['total'] for r in rows),flush=True)
        if not args.smoke:
            write_csv('cu_search.csv',all_rows)
