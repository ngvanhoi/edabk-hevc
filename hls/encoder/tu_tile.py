"""Replay the same TU stream through serialized and overlapping dual-bank RTL."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import re

from system_rtl import (BASE, ROOT, RTL, QUANT, cases, check_pin, compile_entropy,
                        replay, simulate, tool, verilog)


def compile_tile(path):
    verilog(path, (ROOT/'../intra/work/solution/syn/verilog').resolve())
    verilog(path, QUANT)
    tool(path, 'xvlog', '-sv', '-i', RTL/'common', '-i', RTL/'cabac', '-d', 'DIRECT_PARALLEL',
         ROOT/'parallel_axis.sv', ROOT/'build/tq_parallel.sv', RTL/'transform/hevc_transform.sv',
         RTL/'transform/hevc_dequant.sv', ROOT/'intra_tq.sv', ROOT/'tu_tile.sv', ROOT/'blocks/tq/tu_tile_tb.sv')
    tool(path, 'xelab', 'tu_tile_tb', '-timescale', '1ns/1ps', '-s', 'tile')
    compile_entropy(path)


def pack(path, nctu):
    starts = list(map(int, (path/'ctu.starts').read_text().split()))
    hints = list(map(int, (path/'tu.pairs').read_text().split()))
    if (len(starts) != nctu or starts != sorted(set(starts)) or starts[0] != 0
            or starts[-1] >= len(hints) or not hints or hints[-1] or set(hints)-{0, 1}):
        raise ValueError('invalid CTU offsets or dependencies')
    cache = [None, None]
    words = samples = updates = 0
    with (path/'tu.vec').open() as inp, (path/'tu_tile.vec').open('w') as stream, \
            (path/'tu_tile.expected').open('w') as expected:
        stream.write(' '*60+'\n')
        for i, hint in enumerate(hints):
            tag, *header = next(inp).split()
            s,m,q,total,eff,c,order,cbf,hide,ts,rot,dst = map(int, header)
            first = int(next(inp))
            if tag!='TU' or not 2<=s<=5 or first not in range(32):
                raise ValueError(header)
            size = 1 << (2*s)
            prices = [int(next(inp)) & 0xffffffff for _ in range(512)]
            scan = [int(next(inp)) for _ in range(size)]
            groups = [int(next(inp)) for _ in range(size//16)]
            if sorted(scan)!=list(range(size)) or sorted(groups)!=list(range(size//16)):
                raise ValueError('bad scan or group permutation')
            refs = [tuple(map(int, next(inp).split())) for _ in range((2<<s)+1)]
            src = []
            for j in range(size):
                x, level, pixel = map(int, next(inp).split())
                src.append(x)
                value = ((j==size-1)<<56) | (total<<24) | ((level&65535)<<8) | pixel
                expected.write(f'{size if j==0 else 0} {value:015x}\n')
            # The model supplies dependency information, never lane numbers.
            independent = i>0 and hints[i-1]
            if independent:
                ps,pq,pc,pts,pdst,prefs,psrc = previous
                luma = pc==c==0 and prefs==refs and psrc==src
                if (i in starts or hint or s!=ps or q!=pq or ts or pts or dst!=pdst
                        or not (luma or (pc,c)==(1,2))):
                    raise ValueError(f'invalid independent pair at {i}')
            previous = s,q,c,ts,dst,refs,src
            refresh = prices!=cache[i%2]
            cache[i%2] = prices
            updates += refresh
            cfg = (s | m<<3 | q<<9 | eff<<15 | c<<21 | order<<23 | cbf<<25 | hide<<28 |
                   ts<<29 | rot<<30 | dst<<31 | first<<32 | independent<<37 | refresh<<38)
            stream.write(f'{int(i in starts)} 0 {cfg:020x}\n')
            length = max(size, 512 if refresh else 0)
            for j in range(length):
                value = src[j] | scan[j]<<24 if j<size else 0
                if j<len(refs):
                    value |= refs[j][0]<<8 | refs[j][1]<<16
                if j<len(groups):
                    value |= groups[j]<<34
                if refresh and j<512:
                    value |= prices[j]<<40
                stream.write(f'0 {int(j==length-1)} {value:020x}\n')
            words += 1+length
            samples += size
        if inp.read().strip():
            raise ValueError('trailing TU')
        stream.seek(0)
        stream.write(f'{len(hints)} {words} {samples}')
    return len(hints), samples, words, updates, sum(hints)


def run(job):
    case, yuv, modes = job
    path = BASE/'tu_tile'/case
    path.mkdir(parents=True, exist_ok=True)
    w, h = (128 if case=='adjacent' else 64), 64
    (path/'src.yuv').write_bytes(yuv)
    compile_tile(path)
    rows = []
    for stale in ('ctu.starts','tu.pairs'):
        (path/stale).unlink(missing_ok=True)
    with replay(path, 'src.yuv', w, h, joint=True):
        n, samples, words, refresh, hints = pack(path, w//64)
        if 'PASS CABAC' not in simulate(path,'entropy','cabac','REPLAY'):
            raise ValueError('CABAC failed')
        reference = None
        for mode in modes:
            (path/'trial.out').unlink(missing_ok=True)
            log = simulate(path, 'tile', mode, mode.upper())
            if f'PASS TILE {n} TU {samples} samples' not in log:
                raise ValueError('incomplete replay '+case+' '+mode)
            output = (path/'trial.out').read_bytes()
            if not output or (reference is not None and reference!=output):
                raise ValueError('output order or data changed')
            reference = output
            result, = re.findall(r'RESULT (cycles=.*)', log)
            stats = {k:int(x) for k,x in re.findall(r'(\w+)=(\d+)',result)}
            offsets = list(map(int,re.findall(r'CTU_START tick=(\d+)',log)))
            if (len(offsets)!=w//64 or stats['pairs']>hints or
                    stats['load'] < words-n or (mode=='dual' and hints and not stats['both'])):
                raise ValueError(f'invalid counters {case} {stats}')
            rows.append(dict(case=case, mode=mode, ctus=len(offsets), tus=n, samples=samples,
                             input_words=words, price_updates=refresh, eligible=hints,
                             interval=offsets[1]-offsets[0] if len(offsets)==2 else '', **stats))
    print('VERIFIED', rows, flush=True)
    return rows


def main():
    check_pin()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--case', choices=['synthetic','center','corner','flat','adjacent'])
    parser.add_argument('--mode', choices=['serial','dual','stress'])
    args=parser.parse_args()
    clips=cases()
    # Join the two real crops horizontally, plane by plane, then encode as
    # one 128x64 picture. The second CTU uses the first CTU's real boundary.
    clips['adjacent']=b''.join(clips[k][j:j+pitch] for start,pitch in
                               [(0,64),(4096,32),(5120,32)] for j in
                               range(start,start+pitch*pitch,pitch) for k in ('center','corner'))
    tasks=[(k,v,[args.mode] if args.mode else ['serial','dual','stress'])
           for k,v in clips.items() if not args.case or k==args.case]
    with ThreadPoolExecutor(args.jobs) as pool:
        rows=[row for group in pool.map(run,tasks) for row in group]
    name='tu_tile_subset.csv' if args.case or args.mode else 'tu_tile.csv'
    with (BASE/name).open('w',newline='') as f:
        writer=csv.DictWriter(f,fieldnames=rows[0],lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


if __name__=='__main__':
    main()
