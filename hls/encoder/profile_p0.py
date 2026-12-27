"""Compare all 4-lane implementations to b698e94 on one Gen 2.2 trace."""
import csv
import hashlib
import os
import re
import subprocess
import sys

from profile_cycles import BUILD, EXPECTED, collect


def replay(option, name):
    subprocess.run([sys.executable, 'cabac.py', '--joint', *option], check=True)
    for suffix, digest in EXPECTED.items():
        output = BUILD/'cabac'/('replay_64x64.' + suffix)
        if hashlib.sha256(output.read_bytes()).hexdigest() != digest:
            raise ValueError(f'{name} changed the {suffix} hash')
    log = (BUILD/(name+'.log')).read_text()
    if 'PASS 1678 Intra TQ RTL transactions' not in log:
        raise ValueError('Incomplete TU replay')
    if option and 'PAIRS luma=340 chroma=376 singles=246' not in log:
        raise ValueError('Changed schedule')
    if name == 'pipetu' and not re.search(r'OVERLAP forward_quant=[1-9]\d* quant_inverse=[1-9]\d*', log):
        raise ValueError('No pipeline overlap')
    cycles, = re.findall(r'PROFILE total_cycles=(\d+)', log)
    return int(cycles)


def main():
    os.chdir(BUILD.parent)
    if os.getenv('HEVC_RACE'):
        raise SystemExit('Clear HEVC_RACE to compare the synthetic CTU')
    if 'PASS 56 Intra' not in (BUILD/'mixed.log').read_text():
        raise ValueError('Run rtl.py --paired --pipe first')
    single = replay([], 'trials')
    paired = replay(['--paired'], 'paired')
    pipe = replay(['--pipe'], 'pipetu')
    baseline = BUILD.parents[2]/'docs/reports/data/issue-18-tu/cycles.csv'
    with baseline.open() as source:
        old = {(r['tu_engines'], r['size']):int(r['cycles']) for r in csv.DictReader(source)
               if r['transform_lanes']=='4'}
    pre = iter([24274, 78899, 161416, 954490])
    rows = []
    for name, size, count, _, cycles in collect():
        if name == 'preanalysis':
            rows.append((name, size, count, next(pre), cycles))
        elif name == 'trials':
            rows.append(('single', size, count, old['1',size], cycles))
    rows.extend([('paired', 'total', 1678, old['2','total'], paired),
                 ('pipelined', 'total', 1678, old['1','total'], pipe)])
    with (BUILD/'p0_cycles.csv').open('w',newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['test','size','transactions','cycles_b698e94','cycles','reduction_pct'])
        for row in rows:
            writer.writerow([*row, round(100*(1-row[4]/row[3]),2)])
    print(f'PASS replay hashes and overlap, pipeline vs current single {100*(1-pipe/single):.2f}% fewer cycles')


if __name__ == '__main__':
    main()
