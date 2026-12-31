"""Generate four-CTU ROMs and simulate both correct data and an injected mismatch."""
from partition_axis import WORK as AXIS
from system_cpu import ROOT, BASE, check_pin
from system_rtl import simulate, tool, verilog

WORK = BASE/'partition_bist'


def main():
    check_pin()
    WORK.mkdir(parents=True, exist_ok=True)
    data = (AXIS/'input.mem').read_text().splitlines()
    golden = (AXIS/'expected.mem').read_text().splitlines()
    ends = [0] + [i+1 for i, word in enumerate(golden) if int(word, 16) >> 160]
    if len(data) != 896*85 or len(ends) != 897 or ends[-1] != len(golden):
        raise ValueError('Run partition_axis.py first')
    # One full, right-edge, bottom-edge and corner CTU across the four QPs.
    positions = (0, 224+6, 448+21, 672+27)
    src = [s for i in positions for s in data[85*i:85*(i+1)]]
    dst = [s for i in positions for s in golden[ends[i]:ends[i+1]]]
    (WORK/'bist_input.mem').write_text('\n'.join(src)+'\n')
    (WORK/'bist_size.svh').write_text(f'localparam int NUM_TUS={len(dst)};\n')
    expected = WORK/'bist_expected.mem'
    good = '\n'.join(dst)+'\n'
    expected.write_text(good)
    verilog(WORK, ROOT/'hls_partition/solution/syn/verilog')
    tool(WORK, 'xvlog', '-sv', '-i', WORK, ROOT/'blocks/decision/partition_axis.sv',
         ROOT/'blocks/decision/partition_bist.sv', ROOT/'blocks/decision/partition_bist_tb.sv')
    tool(WORK, 'xelab', 'partition_bist_tb', '-timescale', '1ns/1ps', '-s', 'bist')
    if 'PASS BIST fault=0' not in simulate(WORK, 'bist', 'clean'):
        raise ValueError('ROM replay failed')
    try:
        dst[3] = f'{int(dst[3], 16)^1:041x}'
        expected.write_text('\n'.join(dst)+'\n')
        if 'PASS BIST fault=1' not in simulate(WORK, 'bist', 'fault', 'FAULT'):
            raise ValueError('Undetected corruption')
    finally:
        expected.write_text(good)


if __name__ == '__main__':
    main()
