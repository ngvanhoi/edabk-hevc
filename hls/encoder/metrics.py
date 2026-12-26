"""Collect the latest paired benchmark and routed Vivado reports. No Fmax signoff."""
import csv
import json
import re
from pathlib import Path

base=Path('build')
def extract(path,pattern):
    m=re.search(pattern,path.read_text(),re.M)
    if not m:
        raise ValueError(f'Missing {pattern} in {path}')
    return m.groups()

def measure(top,prefix):
    def read(suffix,pattern):
        return extract(base/(prefix+'_'+suffix+'.rpt'),pattern)
    setup,hold=read('route_timing',r'WNS\(ns\).*\n.*\n\s*([-\d.]+)\s+\S+\s+\S+\s+\S+\s+([-\d.]+)')
    internal=[read('internal_'+name,r'^Slack .*?:\s*([-\d.]+)ns')[0] for name in ['max','min']]
    resources=[read('route_util',r'^\| '+label+r'\s+\|\s+([\d.]+)')[0]
               for label in ['CLB LUTs','CLB Registers','Block RAM Tile','DSPs','URAM']]
    period=float(extract(base/(prefix+'.xdc'),r'create_clock -period ([\d.]+)')[0])
    return [top,*resources,period,setup,hold,*internal,round(1000/(period-float(internal[0])),2)]

if __name__=='__main__':
    with (base/'route.csv').open('w',newline='') as out:
        writer=csv.writer(out)
        writer.writerow(['top','lut','ff','bram36','dsp','uram','period_ns','wns_ns','whs_ns',
                         'internal_setup_ns','internal_hold_ns','estimated_setup_only_mhz'])
        for top,prefix in [('cabac_tile_top','cabac_tile_top/cabac_tile_top'),
                           ('cabac_timing_probe','probe/cabac_timing_probe'),
                           ('hevc_tq_top','hevc_tq_top/hevc_tq_top'),('intra_tq','tu')]:
            writer.writerow(measure(top,prefix))
    rows=json.loads((base/'bench/results.json').read_text())
    with (base/'benchmark.csv').open('w',newline='') as out:
        writer=csv.writer(out)
        writer.writerow(['qp','fps21','fps22','delta_fps_pct','kbps21','kbps22','delta_rate_pct',
                         'psnr21','psnr22','delta_psnr_db'])
        for a,b in zip(rows[::2],rows[1::2]):
            if (a['version'],b['version'])!=('21','22') or a['qp']!=b['qp']:
                raise ValueError('unpaired benchmark')
            values=[]
            for k in ['fps','kbps','psnr']:
                values.extend([a[k],b[k],b[k]-a[k] if k=='psnr' else (b[k]/a[k]-1)*100])
            writer.writerow([a['qp'],*(round(x,4) for x in values)])
