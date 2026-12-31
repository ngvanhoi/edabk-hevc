"""After partition_profile.py, replay back-to-back CTUs through the AXI bridge."""
import math
import re
from statistics import mean

from system_cpu import BASE, ROOT, check_pin, write_csv
from system_rtl import simulate, tool, verilog

WORK = BASE / 'partition_axis'


def vectors():
    words = count = 0
    qps = []
    with (BASE/'partition/all.vec').open() as f, (WORK/'input.mem').open('w') as src, \
            (WORK/'expected.mem').open('w') as dst:
        for header in f:
            w, h, qp, n, rate, dist = map(int, header.split())
            if not 1 <= n <= 256:
                raise ValueError(header)
            qps.append(qp)
            for slot in range(85):
                bits, d, flag, skip, nxn = map(int, next(f).split())
                value = bits | d << 64 | flag << 128 | skip << 160 | nxn << 161
                if not slot:
                    value |= w << 162 | h << 169 | qp << 176
                src.write(f'{value:048x}\n')
                words += 1
            for j in range(n):
                value = int(next(f)) | rate << 32 | dist << 96 | (j == n-1) << 160
                dst.write(f'{value:041x}\n')
                count += 1
    if qps != [q for q in (22, 27, 32, 37) for _ in range(224)]:
        raise ValueError('Run partition_profile.py first')
    (WORK/'dimensions.svh').write_text(f'localparam int WORDS={words}, TUS={count};\n')
    return qps, count


def main():
    check_pin()
    WORK.mkdir(parents=True, exist_ok=True)
    qps, count = vectors()
    verilog(WORK, ROOT/'hls_partition/solution/syn/verilog')
    tool(WORK, 'xvlog', '-sv', '-i', WORK, ROOT/'blocks/decision/partition_axis.sv', ROOT/'blocks/decision/partition_axis_tb.sv')
    tool(WORK, 'xelab', 'partition_axis_tb', '-timescale', '1ns/1ps', '-s', 'axis')
    rows = []
    for mode in ('open', 'stall'):
        log = simulate(WORK, 'axis', mode, mode.upper())
        values = [tuple(map(int, m)) for m in re.findall(r'CTU (\d+) (\d+) (\d+)', log)]
        passed = re.findall(r'PASS AXIS (\d+) TUs wait=(\d+) blocked=(\d+)', log)
        if len(values) != len(qps) or len(passed) != 1 or int(passed[0][0]) != count:
            raise ValueError('Incomplete AXI replay')
        for qp in (22, 27, 32, 37):
            v = [m for q, m in zip(qps, values) if q == qp]
            intervals = [b[0]-a[0] for a, b in zip(v, v[1:])]
            latency = sorted(end-start for start, end, _ in v)
            blocked = sum(m[2] for m in v)
            if min(intervals + latency) <= 0 or bool(blocked) != (mode == 'stall'):
                raise ValueError('Unexpected timing')
            rows.append(dict(mode=mode, qp=qp, ctus=len(v), intervals=len(intervals),
                             mean_interval=round(mean(intervals), 2), mean_latency=round(mean(latency), 2),
                             p95_latency=latency[math.ceil(.95*len(v))-1], blocked=blocked))
        if int(passed[0][2]) != sum(m[2] for m in values):
            raise ValueError('Stall count mismatch')
    write_csv('partition_axis.csv', rows)
    print((BASE/'partition_axis.csv').read_text())


if __name__ == '__main__':
    main()
