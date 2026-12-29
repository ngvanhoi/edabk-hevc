"""Measure precomputed SATD reuse by block size without changing the model."""
from collections import Counter
import os
from pathlib import Path
from random import Random
import subprocess

from system_cpu import BASE, ROOT, MODEL, check_pin, decode, write_csv
from system_rtl import cases, tool

WORK = BASE/'satd_usage'


def build():
    lib=MODEL/'source/Lib'
    ref=ROOT/'build/ref22'
    for unit,points in {
        'IntraPreAnalysis': [
            ('m_preTable.puFlags.fill(0u);', 'event(0, cfg.clipW, cfg.clipH);'),
            ('m_preTable.satd[slot][i] = static_cast<uint32_t>(had);','event(1, slot, puW);')],
        'IntraRdoSearch': [
            ('rankMode(modes[i], table.satd[slot][i]);','event(2, slot, puArea.width);'),
            ('EDABK_BENCH_ADD_LATE_SATD_SAMPLES(puArea.width, puArea.height);',
             'event(3, slot, puArea.width);')]
    }.items():
        code=(lib/'EncoderLib'/(unit+'.cpp')).read_text()
        for point,probe in points:
            if code.count(point)!=1:
                raise ValueError(point)
            code=code.replace(point,probe+'\n    '+point)
        (WORK/(unit+'.cpp')).write_text('extern void event(unsigned,unsigned,unsigned);\n'+code)
    (WORK/'events.cpp').write_text(r'''
#include <cstdio>
#include <cstdlib>
void event(unsigned kind, unsigned slot, unsigned size) {
    static FILE* f=std::fopen("satd.events","w");
    if(!f || std::fprintf(f,"%u %u %u\n",kind,slot,size)<0) std::abort();
}
''')
    objects=ref/'source/App/EncApp/CMakeFiles/EncApp.dir'
    tool(WORK,'g++','-std=gnu++17','-O3','-DNDEBUG','-I',lib,'-I',lib/'EncoderLib','-I',lib/'CommonLib',
         'events.cpp','IntraPreAnalysis.cpp','IntraRdoSearch.cpp',*sorted(objects.glob('*.cpp.obj')),
         ref/'lib/libEncoderLib.a',ref/'lib/libCommonLib.a','-o','usage.exe')


def count(name,w,h):
    groups={}
    ctus=Counter()
    with (WORK/'satd.events').open() as f:
        for line in f:
            kind,slot,size=map(int,line.split())
            if kind==0:
                region='edge' if min(slot,size)<64 else 'full'
                ctus[region]+=1
                seen=Counter()
                continue
            stats=groups.setdefault((region,size),Counter())
            key=slot,size
            if kind==1:
                stats['computed']+=1
                seen[key]+=1
            elif kind==2:
                if seen[key]<7:
                    raise ValueError('read without precomputation')
                stats['reads']+=1
                if seen[key]<14:
                    stats['used']+=1
                seen[key]+=1
            elif kind==3:
                stats['late']+=1
            else:
                raise ValueError(line)
    if sum(ctus.values())!=((w+63)//64)*((h+63)//64):
        raise ValueError('unexpected CTU count')
    for (region,size),v in sorted(groups.items()):
        unused=v['computed']-v['used']
        if unused<0 or v['used']%7 or v['computed']%7:
            raise ValueError(v)
        yield dict(case=name,region=region,ctus=ctus[region],size=size,
                   computed=v['computed'],used=v['used'],repeat_reads=v['reads']-v['used'],
                   unused=unused,late=v['late'],unused_samples=unused*size*size)


def main():
    check_pin()
    WORK.mkdir(parents=True, exist_ok=True)
    build()
    rng=Random(311)
    clips=cases()
    clips['noise']=bytes(rng.randrange(256) for _ in range(6144))
    with Path(os.environ['HEVC_RACE']).open('rb') as file:
        clips['race']=file.read(416*240*3//2)
    rows=[]
    for name,data in clips.items():
        w,h=(416,240) if name=='race' else (64,64)
        (WORK/'src.yuv').write_bytes(data)
        (WORK/'satd.events').unlink(missing_ok=True)
        for tag,exe in [('ref',ROOT/'build/ref22/bin/EncApp.exe'),('usage',WORK/'usage.exe')]:
            subprocess.run([exe,'-c',MODEL/'cfg/encoder_intra_main.cfg','--mode=fast',
                            '-wdt',str(w),'-hgt',str(h),'-fr','30','-f','1','-q','32',
                            '-i','src.yuv','-b',tag+'.bin','-o',tag+'.yuv'],cwd=WORK,check=True)
        for suffix in ('.bin','.yuv'):
            actual=(WORK/('usage'+suffix)).read_bytes()
            if not actual or actual!=(WORK/('ref'+suffix)).read_bytes():
                raise ValueError(name+suffix)
        if os.getenv('HEVC_HM'):
            decode(WORK,'usage',os.environ['HEVC_HM'])
        rows.extend(count(name,w,h))
    write_csv('satd_usage.csv',rows)


if __name__=='__main__':
    main()
