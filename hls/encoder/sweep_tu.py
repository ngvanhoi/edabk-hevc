"""Compare four Intra + TQ configurations on the same Gen 2.2 trace."""
import csv
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys

from profile_cycles import BUILD, EXPECTED, tu_cycles


def run(*args):
    subprocess.run([sys.executable, *args], check=True)


def replay(paired):
    run('cabac.py', '--joint', *(['--paired'] if paired else []))
    for extension, expected in EXPECTED.items():
        image = BUILD/'cabac'/('replay_64x64.' + extension)
        if hashlib.sha256(image.read_bytes()).hexdigest() != expected:
            raise ValueError('Gen 2.2 replay mismatch in ' + extension)
    log = (BUILD/('paired.log' if paired else 'trials.log')).read_text()
    if paired:
        match = re.search(r'PAIRS luma=(\d+) chroma=(\d+) singles=(\d+) result_stalls=(\d+)', log)
        if not match or match.groups()[:3] != ('340', '376', '246') or int(match[4]) == 0:
            raise ValueError('Incomplete paired trial coverage')
    return log


def sweep():
    reference = BUILD.parents[2]/'docs/reports/data/issue-18-fast/cycles.csv'
    with reference.open() as source:
        baseline = [int(r['cycles']) for r in csv.DictReader(source) if r['test'] == 'trials']
    if len(baseline) != 5:
        raise ValueError('Missing reference measurements')
    for lanes in (8, 4):
        run('rtl.py', '--paired', *(['--wide'] if lanes == 8 else []))
        single = replay(False)
        stats = re.findall(r'STAGES size=(\d+) quant_run=(\d+) transform_issue=(\d+)', single)
        if [n for n, _, _ in stats] != ['4', '8', '16', '32']:
            raise ValueError('Missing stage counters')
        for i, (_, size, count, old, cycles) in enumerate(
                tu_cycles('trials', 1678, [1198, 352, 112, 16], baseline)):
            quant, transform = stats[i][1:] if i < 4 else ('', '')
            yield lanes, 1, size, count, old, cycles, quant, transform
        paired = replay(True)
        cycles, = re.findall(r'PROFILE total_cycles=(\d+)', paired)
        yield lanes, 2, 'total', 1678, baseline[-1], int(cycles), '', ''


if __name__ == '__main__':
    os.chdir(BUILD.parent)
    if os.getenv('HEVC_RACE'):
        raise SystemExit('Unset HEVC_RACE for the reference 64x64 CTU')
    run('host.py', '--trace')
    rows = list(sweep())
    with (BUILD/'tu_sweep.csv').open('w', newline='') as out:
        writer = csv.writer(out, lineterminator='\n')
        writer.writerow(['transform_lanes', 'tu_engines', 'size', 'trials', 'cycles_81e5e45',
                         'cycles', 'quant_run', 'transform_issue', 'reduction_pct'])
        for row in rows:
            writer.writerow([*row, round(100*(1-row[5]/row[4]), 2)])
    print('PASS all four TU configurations and replay hashes, wrote build/tu_sweep.csv')
