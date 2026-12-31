"""Audit the complete M2.2 run, with both backpressure settings and HM."""
import argparse
import csv
import re
from math import ceil
from statistics import mean

from cu_search import CASES, WORK, case_dir
from ctu_refs_results import route, replay
from system_cpu import BASE, check_pin, write_csv


def frontend(work):
    path=work/'live'
    log=(path/'shortlist.log').read_text()
    pu=int(re.search(r'PASS RMD (\d+)',log)[1])
    cycles=list(map(int,(path/'checked/rank.cycles').read_text().splitlines()))
    if pu!=len(cycles) or 'Fatal:' in log:
        raise ValueError('Incomplete live PU trace')
    for name in ('rtl.modes','rank.cycles'):
        if (path/'checked'/name).read_bytes()!=(case_dir(CASES[0])/name).read_bytes():
            raise ValueError('Inconsistent live PU trace')
    util=(BASE/'rmd_table/util.rpt').read_text()
    row=dict(width=64,height=64,qp=32,pu=pu,pre_cycles=int(re.search(r'LIVE PRE (\d+)',log)[1]),
             rank_cycles=sum(cycles),synth_top='rmd_table')
    for k,label in [('lut','CLB LUTs'),('ff','CLB Registers'),('bram36','Block RAM Tile'),('dsp','DSPs')]:
        row[k]=re.search(r'\|\s*'+label+r'\*?\s*\|\s*([0-9.]+)',util)[1]
    return row


def summary(rows):
    result=[]
    for case in CASES:
        w,h,q,_=case
        xy=[(x,y) for y in range(0,h,64) for x in range(0,w,64)]
        hw=case_dir(case)
        if len((hw/'rtl.refs').read_text().splitlines())!=259*len(xy):
            raise ValueError('Reference count')
        selected=[r for r in rows if (r['width'],r['height'],r['qp'])==(w,h,q)]
        modes=[[r for r in selected if r['mode']==m] for m in ('open','stall')]
        for group in modes:
            if [(r['x'],r['y']) for r in group]!=xy:
                raise ValueError('Raster mismatch')
        for a,b in zip(*modes):
            if (a['waits'] or b['waits']<510 or a['compute']!=b['compute']
                    or b['total']-a['total']!=b['waits']):
                raise ValueError('Stall accounting')
        normal=modes[0]
        words=sum(min(64,w-r['x'])*min(64,h-r['y'])*3//8 for r in normal if not r['repair'])
        if words!=len((hw/'rtl.pixels').read_text().splitlines()):
            raise ValueError('Pixel count')
        row=dict(width=w,height=h,qp=q,ctus=len(xy))
        outcomes='kept split_parent rejected_child other_pu'.split()
        for key in 'repair trials visited split nxn aborted pu late tu4 tu8 tu16 tu32 ts rank_cycles'.split()+outcomes:
            row[key]=sum(r[key] for r in normal)
        row['tu']=sum(row[k] for k in ('tu4','tu8','tu16','tu32'))
        if any(sum(r[k] for k in outcomes)!=sum(r[k] for k in ('tu4','tu8','tu16','tu32')) for r in normal):
            raise ValueError('Missing TU attribution')
        if row['pu']!=len((hw/'rtl.modes').read_text().splitlines()):
            raise ValueError('PU count')
        for name,data,key in [('compute',normal,'compute'),('open',normal,'total'),('stall',modes[1],'total')]:
            values=sorted(r[key] for r in data)
            row[name+'_avg']=round(mean(values),2)
            row[name+'_p95']=values[ceil(.95*len(values))-1]
        result.append(row)
    if len(rows)!=2*sum(r['ctus'] for r in result):
        raise ValueError('Unexpected rows')
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--route',action='store_true')
    args=parser.parse_args()
    check_pin()
    with (BASE/'cu_search.csv').open() as f:
        data=[{k:int(v) if v.isdigit() else v for k,v in r.items()} for r in csv.DictReader(f)]
    write_csv('cu_search_summary.csv',summary(data))
    write_csv('cu_search_replay.csv',[replay(case,case_dir) for case in CASES])
    if args.route:
        write_csv('cu_search_route.csv',[route('cu_commit')])
        write_csv('cu_search_frontend.csv',[frontend(WORK)])
