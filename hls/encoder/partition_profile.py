"""Replay completed CU costs in XSim and count (without taking) luma mode cuts.

Prerequisites in hls/encoder: system_cpu.py outputs, hls_partition from run.tcl,
HEVC_RACE pointing to the same 416x240 source, MinGW and Vivado on PATH.
"""
import csv
import math
import os
import re
import statistics
import subprocess

from system_cpu import BASE, MODEL, ROOT, check_pin, write_csv
from system_rtl import simulate, tool, verilog

WORK = BASE / 'partition'
REF = ROOT / 'build/ref22'
LIB = MODEL / 'source/Lib'


def inject(code, old, new):
    if code.count(old) != 1:
        raise ValueError('Check model instrumentation point: ' + old)
    return code.replace(old, new)


def build():
    # Reuse the same partition checks as host.py, before bin-budget fallback.
    header = (ROOT / 'adapters.h').read_text()
    point = 'requireKernel(k==count);'
    header = inject(header, point, point + r'''
        static FILE* stream = std::fopen("ctus.vec", "w");
        requireKernel(stream != nullptr);
        std::fprintf(stream,"%u %u %d %d %llu %llu\n",width,height,qp,count,rate,ssd);
        for (int j=0;j<85;++j)
            std::fprintf(stream,"%llu %llu %u %u %u\n",bits[j],dist[j],flag[j],skip[j],nxn[j]);
        for (int j=0;j<count;++j) std::fprintf(stream,"%u\n",tus[j]);''')
    (WORK / 'profile.h').write_text(header)
    cu = (LIB / 'EncoderLib/FlatEncCu.cpp').read_text()
    cu = inject(cu, '  int sp = 0;', '  PartitionTrace trace; int sp = 0;')
    cu = inject(cu, '    bool splitWon = false;', '    int id=trace.record(f); bool splitWon = false;')
    split = 'addSplitFlagFracBits(pic, slice, ctuRsAddr, f.cuArea, d, true, f.splitFracBits);'
    cu = inject(cu, split, 'auto before=f.splitFracBits; ' + split + ' trace.flag[id]=f.splitFracBits-before;')
    cap = 'enforceCtuBinBudget(pic, ctuRsAddr, slice, f);'
    cu = inject(cu, cap, '''trace.verify(f, std::min(64u,picWidth-unsigned(f.cuArea.x)),
                      std::min(64u,picHeight-unsigned(f.cuArea.y)),slice.sliceQp);
      ''' + cap)
    (WORK / 'cu.cpp').write_text('#include "profile.h"\n' + cu)

    # A conservative shadow bound. Each later mode with multiple TUs has one
    # opportunity to cut, even if the bound is exceeded at multiple leaves.
    search = (LIB / 'EncoderLib/IntraRdoSearch.cpp').read_text()
    point = 'Distortion modeDistY = 0;'
    search = inject(search, point, point + '''
      bool marked = false;
      const bool eligible = numPuLeaves > 1 && bestPuCost != FixedPointRdCost::kMaxCost;
      if (eligible) {
        ++profile.eligible;
        // Even an ideal test after TU 0 cannot save more than this suffix.
        for (int j=1;j<numPuLeaves;++j) {
          ++profile.possible;
          profile.samples+=m_trialCu.rqt.nodes[puLeaves[j]].lumaArea.area();
        }
      }''')
    point = 'modeDistY += distTmp;'
    search = inject(search, point, point + '''
        if (eligible && !marked && li+1 < numPuLeaves &&
            FixedPointRdCost::calcRdCostFracBitsQ16(0,modeDistY,m_trialCu.qp) > bestPuCost) {
          marked=true;
          ++profile.hits;
          for (int j=li+1;j<numPuLeaves;++j) {
            ++profile.tus;
            profile.pixels+=m_trialCu.rqt.nodes[puLeaves[j]].lumaArea.area();
          }
        }''')
    point = 'if (modeCost < bestPuCost)'
    search = inject(search, point, 'if (marked && modeCost <= bestPuCost) std::abort();\n      ' + point)
    (WORK / 'search.cpp').write_text(r'''
#include <cstdio>
#include <cstdlib>
static struct Shadow {
    unsigned long long eligible=0,hits=0,tus=0,pixels=0,possible=0,samples=0;
    ~Shadow() {
        FILE* out=std::fopen("shadow.txt","w");
        if (!out) std::abort();
        std::fprintf(out,"%llu %llu %llu %llu %llu %llu\n",eligible,hits,tus,pixels,possible,samples);
        std::fclose(out);
    }
} profile;
''' + search)
    objects = REF / 'source/App/EncApp/CMakeFiles/EncApp.dir'
    tool(WORK, 'g++', '-std=gnu++17', '-O3', '-DNDEBUG', '-I', LIB, '-I', LIB/'EncoderLib',
         '-I', LIB/'CommonLib', 'cu.cpp', 'search.cpp', ROOT/'blocks/decision/partition.cpp',
         *sorted(objects.glob('*.cpp.obj')), REF/'lib/libEncoderLib.a', REF/'lib/libCommonLib.a',
         '-o', 'measure.exe')


def capture():
    with (BASE / 'workload.csv').open() as f:
        workloads = {r['case']: r for r in csv.DictReader(f)}
    clip = os.path.abspath(os.environ['HEVC_RACE'])
    with (WORK / 'all.vec').open('w') as stream:
        for qp in (22, 27, 32, 37):
            case = f'416x240_t1_q{qp}'
            for name in ('ctus.vec', 'shadow.txt', 'check.bin', 'check.yuv'):
                (WORK/name).unlink(missing_ok=True)
            subprocess.run([WORK/'measure.exe', '-c', MODEL/'cfg/encoder_intra_main.cfg',
                            '--mode=fast', '-i', clip, '-wdt','416','-hgt','240','-fr','30',
                            '-f','8','-q',str(qp),'-b','check.bin','-o','check.yuv'], cwd=WORK, check=True)
            for ext in ('bin','yuv'):
                golden = (BASE/case/('release.'+ext)).read_bytes()
                if not golden or (WORK/('check.'+ext)).read_bytes() != golden:
                    raise ValueError('Model output mismatch: '+case)
            stream.write((WORK/'ctus.vec').read_text())
            eligible,hits,tus,pixels,possible,samples = map(int,(WORK/'shadow.txt').read_text().split())
            r = workloads[case]
            yield dict(qp=qp,ctus=int(r['CTUs']),eligible=eligible,hits=hits,remaining_tus=tus,
                       remaining_samples=pixels,max_cut_tus=possible,max_cut_samples=samples,
                       all_tus=int(r['TU_calls']),all_samples=int(r['TU_samples']))


def main():
    check_pin()
    WORK.mkdir(parents=True,exist_ok=True)
    build()
    rows = list(capture())
    verilog(WORK, ROOT/'hls_partition/solution/syn/verilog')
    tool(WORK, 'xvlog', '-sv', ROOT/'blocks/decision/partition_profile_tb.sv')
    tool(WORK, 'xelab','partition_profile_tb','-timescale','1ns/1ps','-s','partition_profile')
    log = simulate(WORK, 'partition_profile','reducer')
    times = re.findall(r'REDUCE qp=(\d+) cycles=(\d+)',log)
    if 'PASS partition' not in log or len(times) != sum(row['ctus'] for row in rows):
        raise ValueError('Incomplete RTL replay')
    for row in rows:
        ticks = sorted(int(t) for q,t in times if int(q)==row['qp'])
        if len(ticks)!=row['ctus'] or min(ticks)<=0:
            raise ValueError('Unexpected CTU count or timing')
        row.update(min_cycles=ticks[0],avg_cycles=round(statistics.mean(ticks),2),
                   p95_cycles=ticks[math.ceil(.95*len(ticks))-1],max_cycles=ticks[-1])
    write_csv('partition.csv',rows)
    print((BASE/'partition.csv').read_text())


if __name__ == '__main__':
    main()
