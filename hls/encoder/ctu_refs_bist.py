"""Run after ctu_refs.py. Generate one small 128x128 ROM test for the controller."""
import re
from system_cpu import BASE, ROOT, check_pin, write_csv
from system_rtl import tool, simulate


def main():
    check_pin()
    work=BASE/'ctu_refs_bist'
    src=BASE/'ctu_refs/128x128_q32'
    work.mkdir(parents=True,exist_ok=True)
    lines=iter((src/'model.vec').read_text().splitlines())
    if next(lines)!='128 128':
        raise ValueError('Expected 128x128 case')
    refs,pixels=[],[]
    for y in (0,64):
        for x in (0,64):
            if next(lines)!=f'{x} {y} 64 64':
                raise ValueError('Unexpected CTU')
            refs.extend(next(lines) for _ in range(259))
            pixels.extend(next(lines) for _ in range(1536))
    if refs!=(src/'rtl.refs').read_text().split()[:1036]:
        raise ValueError('Regenerate and verify RTL outputs first')
    (work/'pixels.mem').write_text('\n'.join(pixels)+'\n')
    target=work/'refs.mem'
    good='\n'.join(refs)+'\n'
    target.write_text(good)
    tool(work,'xvlog','-sv',ROOT/'blocks/reconstruction/ctu_refs.sv',ROOT/'blocks/reconstruction/ctu_refs_bist.sv',ROOT/'blocks/reconstruction/ctu_refs_bist_tb.sv')
    tool(work,'xelab','ctu_refs_bist_tb','-timescale','1ns/1ps','-s','bist')
    rows=[]
    try:
        for flip in [0,1]:
            if flip:
                # First top-left sample of the bottom-right CTU.
                refs[777]=f'{int(refs[777],16)^1:04x}'
                target.write_text('\n'.join(refs)+'\n')
            log=simulate(work,'bist','fault' if flip else 'clean',*(['FAULT'] if flip else []))
            result,=re.findall(r'PASS REFS_BIST fault=(\d+) index=(\d+) cycles=(\d+)',log)
            fault,index,cycles=map(int,result)
            if fault!=flip or index!=(777 if flip else 1035) or 'Fatal:' in log:
                raise ValueError(result)
            rows.append(dict(injected=flip,index=index,cycles=cycles))
    finally:
        target.write_text(good)
    write_csv('ctu_refs_bist.csv',rows)


if __name__=='__main__':
    main()
