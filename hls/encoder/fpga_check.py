"""Check matched Gen 2.2 replay CSVs. Cycle counts alone cannot prove pixel equality."""
import argparse
import csv
import math
from pathlib import Path

REPORTS = Path(__file__).resolve().parents[2] / 'docs/reports/data'
BASELINE = REPORTS / 'issue-18-system'
CASES = {('synthetic', 'stall'): 1678, ('synthetic', 'open'): 1678,
         ('center', 'stall'): 1507, ('corner', 'stall'): 1493, ('flat', 'stall'): 48}
PHASES = 'scan clear prequant prefix levels writeback sdh other'.split()


def rows(path, fields, expected):
    result = {}
    with path.open(encoding='utf-8-sig', newline='') as f:
        for row in csv.DictReader(f):
            key = tuple(row.pop(field) for field in fields)
            if key not in expected or key in result:
                raise ValueError(f'{path}: unexpected or duplicate {key}')
            result[key] = row
    if set(result) != set(expected):
        raise ValueError(f'{path}: missing {set(expected) - set(result)}')
    return result


def traces(path):
    data = rows(path, ['case', 'mode'], CASES)
    for key, record in data.items():
        v = {name: int(x) for name, x in record.items()}
        if (min(v.values()) < 0 or v['trials'] != CASES[key]
                or not 0 < v['run'] <= v['cycles']
                or v['run'] != sum(v[name] for name in PHASES)
                or not 0 < v['bins'] or not 0 < v['cabac']
                or (key[1] == 'open' and v['level_stalls'] + v['rec_stalls'])):
            raise ValueError(f'{path}: invalid counters for {key}')
        data[key] = v
    return data


def compare(before, after):
    a, b = traces(before), traces(after)
    for key in CASES:
        if any(a[key][field] != b[key][field] for field in ('bins', 'cabac')):
            raise ValueError(f'{key}: CABAC reference changed')
        result = dict(case=key[0], mode=key[1], trials=CASES[key])
        for field in ('sdh', 'run', 'cycles'):
            old, new = a[key][field], b[key][field]
            result[field+'_before'] = old
            result[field+'_after'] = new
            result[field+'_saved_pct'] = round(100*(old-new)/old, 2) if old else 'n/a'
        yield result


def axis_stats(path):
    expected = {(mode, str(q)) for mode in ('stall', 'open') for q in (22, 27, 32, 37)}
    for (mode, qp), record in rows(path, ['mode', 'qp'], expected).items():
        interval, latency, p95 = (float(record[k]) for k in ('mean_interval', 'mean_latency', 'p95_latency'))
        blocked = int(record['blocked'])
        if (int(record['ctus']) != 224 or int(record['intervals']) != 223
                or not all(math.isfinite(n) and n > 0 for n in (interval, latency, p95))
                or blocked < 0 or bool(blocked) != (mode == 'stall')):
            raise ValueError(f'{path}: invalid stream counters')
        yield f'AXIS {mode} QP {qp}: interval {interval:.2f}, latency {latency:.2f}, P95 {p95:.0f} cycles'


def budget(folder):
    ctus = math.ceil(3840/64) * math.ceil(2160/64)
    limit = 2 * 250_000_000 / (60 * ctus)
    yield f'4K60: {ctus} CTU/frame, {limit:.2f} cycles/CTU/core (2 x 250 MHz), HW-03: 2500'
    qp_rows = rows(folder/'partition.csv', ['qp'], {(str(q),) for q in (22, 27, 32, 37)})
    for (qp,), r in qp_rows.items():
        lo, avg, p95, hi = (float(r[k+'_cycles']) for k in ['min', 'avg', 'p95', 'max'])
        if int(r['ctus']) != 224 or not (0 < lo <= avg <= hi and lo <= p95 <= hi and math.isfinite(hi)):
            raise ValueError('Invalid partition statistics')
        yield f'Partition QP {qp}: latency mean {avg:.2f}, P95 {p95:.0f} cycles'
    frames = {('416', '240'): 28, ('832', '480'): 104}
    for key, r in rows(folder/'entropy.csv', ['width', 'height'], frames).items():
        cycles = int(r['cycles'])
        avg = cycles / frames[key]
        if (cycles <= 0 or int(r['ctus']) != frames[key]
                or not math.isclose(avg, float(r['cycles_per_ctu']), abs_tol=.005)):
            raise ValueError('Invalid CABAC statistics')
        yield f'CABAC {key[0]}x{key[1]}: {avg:.2f} cycles/CTU with stalls'


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('trace', type=Path)
    p.add_argument('--baseline', type=Path, default=BASELINE)
    p.add_argument('--axis', type=Path)
    args = p.parse_args()
    records = list(compare(args.baseline/'trace.csv', args.trace))
    lines = list(budget(args.baseline))
    if args.axis:
        lines.extend(axis_stats(args.axis))
    for record in records:
        print(' '.join(f'{k}={v}' for k, v in record.items()))
    print(*lines, sep='\n')
