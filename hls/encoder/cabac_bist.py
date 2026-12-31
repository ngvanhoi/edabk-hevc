"""Build ROMs from a verified center CTU and prove the checker detects a bit flip."""
from system_rtl import BASE, ROOT, RTL, check_pin, tool, simulate


def main():
    check_pin()
    src=BASE/'tu_tile/center'
    work=BASE/'cabac_bist'
    work.mkdir(exist_ok=True)
    commands=[int(x,16) for x in (src/'cabac.commands').read_text().split()]
    words=[int(x,16) for x in (src/'cabac.bytes').read_text().split()]
    if not (8<len(words)<65536 and 0<len(commands)<65536 and commands[-1]==0xa000
            and all(0<=x<256 for x in words[:-1]) and 256<=words[-1]<512):
        raise ValueError('Expected a single CABAC packet')
    if bytes(x&255 for x in words)!=(src/'rtl.0.rbsp').read_bytes():
        raise ValueError('Run tu_tile.py first')
    (work/'cabac_sizes.svh').write_text(f'localparam int COMMANDS={len(commands)}, BYTES={len(words)};\n')
    (work/'commands.mem').write_text(''.join(f'{v:016x}\n' for v in commands))
    target=work/'bytes.mem'
    good=''.join(f'{v:03x}\n' for v in words)
    target.write_text(good)
    tool(work,'xvlog','-sv','-i',RTL/'common','-i',RTL/'cabac','-i',work,
         *sorted((RTL/'cabac').glob('*.sv')),ROOT/'blocks/cabac/cabac_bist.sv',ROOT/'blocks/cabac/cabac_bist_tb.sv')
    tool(work,'xelab','cabac_bist_tb','-timescale','1ns/1ps','-s','bist')
    if 'PASS CABAC_BIST fault=0' not in simulate(work,'bist','clean'):
        raise ValueError('CABAC BIST failed')
    try:
        words[7]^=1
        target.write_text(''.join(f'{v:03x}\n' for v in words))
        if 'PASS CABAC_BIST fault=1' not in simulate(work,'bist','fault','FAULT'):
            raise ValueError('missed bad byte')
    finally:
        target.write_text(good)


if __name__=='__main__':
    main()
