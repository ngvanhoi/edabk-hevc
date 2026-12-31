"""Check M2.1 replay and implementation evidence. Run after both route targets."""
import csv
from hashlib import sha256
import re

from ctu_refs import CASES, WORK, folder
from system_cpu import BASE, check_pin, write_csv


def route(top):
    path = BASE/top/'route'
    report = (path/'timing.rpt').read_text()
    util = (path/'util.rpt').read_text()
    status = (path/'route.rpt').read_text()
    def get(pattern, data):
        return re.search(pattern, data).group(1)
    routed = get(r'fully routed nets\.+\s*:\s*(\d+)',status)
    if (routed!=get(r'routable nets\.+\s*:\s*(\d+)',status)
            or get(r'nets with routing errors\.+\s*:\s*(\d+)',status)!='0'
            or any('checking '+test+' (0)' not in report for test in
                   ['no_clock','unconstrained_internal_endpoints','no_input_delay','no_output_delay'])):
        raise ValueError('Check route and constraints '+top)
    data = dict(top=top,period_ns=get(r'\nclk\s+\{[^}]*\}\s+([0-9.]+)',report),nets=routed)
    for key,label in [('lut','CLB LUTs'),('ff','CLB Registers'),('bram36','Block RAM Tile'),
                      ('dsp','DSPs'),('uram','URAM')]:
        data[key]=get(r'\|\s*'+label+r'\s*\|\s*([0-9.]+)',util)
    values=report[report.index('WNS(ns)'):].splitlines()[2].split()
    keys='wns_ns tns_ns setup_fail setup_total whs_ns ths_ns hold_fail hold_total wpws_ns tpws_ns pulse_fail pulse_total'
    if len(values)!=len(keys.split()):
        raise ValueError('Check timing summary')
    data.update(zip(keys.split(),values))
    for delay in ('max','min'):
        text=(path/('internal_'+delay+'.rpt')).read_text()
        data['internal_'+delay+'_ns']=get(r'Slack \(\w+\)\s*:\s*([0-9.\-]+)ns',text)
    return data


def replay(case, locate=folder):
    w,h,qp,n=case
    path=locate(case)
    data=dict(width=w,height=h,qp=qp,frames=n)
    for ext in ('bin','yuv'):
        ref=(path/('release.'+ext)).read_bytes()
        names=['capture','replay']+(['replay.hm'] if ext=='yuv' else [])
        if not ref or any((path/(tag+'.'+ext)).read_bytes()!=ref for tag in names):
            raise ValueError('Replay mismatch '+str(case))
        data[ext+'_bytes']=len(ref)
        data[ext+'_sha256']=sha256(ref).hexdigest()
    if data['yuv_bytes']!=w*h*3*n//2:
        raise ValueError('Unexpected decoded size')
    return data


def frames():
    with (BASE/'ctu_refs.csv').open() as f:
        rows=list(csv.DictReader(f))
    for mode in ('open','stress'):
        log=(WORK/(mode+'.log')).read_text()
        for frame,total in re.findall(r'^FRAME (\d+) (\d+)',log,re.M):
            selected=[r for r in rows if r['mode']==mode and r['frame']==frame]
            head=selected[0]
            gaps=[int(r['start_interval']) for r in selected[1:]]
            if int(total)!=sum(gaps)+int(selected[-1]['cycles'])+1:
                raise ValueError('Bad frame total')
            yield dict(mode=mode,frame=frame,width=head['width'],height=head['height'],qp=head['qp'],
                       ctus=len(selected),cycles=total,first_to_first_min=min(gaps,default=''),
                       first_to_first_max=max(gaps,default=''),
                       retries=sum(int(r['retry']) for r in selected),
                       ref_wait=sum(int(r['ref_wait']) for r in selected))


if __name__=='__main__':
    check_pin()
    write_csv('ctu_refs_frames.csv',list(frames()))
    write_csv('ctu_refs_replay.csv',list(map(replay,CASES)))
    write_csv('ctu_refs_route.csv',[route(top) for top in ('ctu_refs','ctu_refs_bist')])
