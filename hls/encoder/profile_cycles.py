"""Compare XSim results to the fixed set of workloads at commit 368274c."""
import csv
import hashlib
import re
from pathlib import Path

BUILD = Path(__file__).resolve().parent / 'build'
EXPECTED = {
    'bin': '75ac737473df82256fe586eabd2927264f1383976235874a175558f5bec339a7',
    'yuv': 'bcb2bd00e722cb3b33031de1bfd8535b4a8ae9ec768c9377f2d16c06975abe47',
}


def tu_cycles(name, count, sizes, baseline):
    log = (BUILD / (name + '.log')).read_text()
    entries = re.findall(r'PROFILE size=(\d+) trials=(\d+) active_cycles=(\d+)', log)
    totals = re.findall(r'PROFILE total_cycles=(\d+)', log)
    if (f'PASS {count} Intra TQ RTL transactions' not in log or len(totals) != 1
            or [(int(n), int(k)) for n, k, _ in entries] != list(zip((4, 8, 16, 32), sizes))):
        raise ValueError('Missing or incompatible simulation for ' + name)
    for (n, k, cycles), old in zip(entries, baseline):
        yield (name, n, k, old, int(cycles))
    yield (name, 'total', count, baseline[-1], int(totals[0]))


def collect():
    # Active cycles exclude reset and inter-TU idle cycles. Total includes both.
    yield from tu_cycles('direct', 28, [7]*4, [24799, 47433, 139963, 542716, 754944])
    yield from tu_cycles('trials', 1678, [1198, 352, 112, 16],
                         [3966696, 2181458, 2123299, 1115072, 9388208])
    cases = re.findall(r'PASS CTU\s+(\d+) x\s+(\d+) cycles\s+(\d+)', (BUILD/'pre.log').read_text())
    if [(int(w), int(h)) for w, h, _ in cases] != [(8, 8), (16, 24), (64, 64), (64, 64)]:
        raise ValueError('Missing or incompatible preanalysis simulation')
    for (_, _, cycles), label, old in zip(cases, ['8x8', '16x24', '64x64 flat', '64x64 noise'],
                                         [44516, 209128, 568921, 3473438]):
        yield ('preanalysis', label, 1, old, int(cycles))


def main():
    for suffix, expected in EXPECTED.items():
        data = (BUILD/'cabac'/('replay_64x64.' + suffix)).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError('Joint replay changed ' + suffix)
    rows = list(collect())
    with (BUILD/'cycles.csv').open('w', newline='') as out:
        writer = csv.writer(out)
        writer.writerow(['test', 'size', 'transactions', 'cycles_368274c', 'cycles', 'reduction_pct'])
        for name, size, count, old, new in rows:
            if new <= 0:
                raise ValueError('Invalid cycle count')
            writer.writerow([name, size, count, old, new, round(100*(1-new/old), 2)])
    print('PASS joint stream and reconstruction hashes, wrote build/cycles.csv')


if __name__ == '__main__':
    main()
