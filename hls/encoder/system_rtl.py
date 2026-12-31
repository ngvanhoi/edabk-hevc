"""Matched CTU traces and service times. Only the testbenches are instrumented."""
from contextlib import contextmanager
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from statistics import median
from system_cpu import ROOT, MODEL, BASE, check_pin, write_csv, decode

RTL = (ROOT/'../../rtl').resolve()
SIM = (ROOT/'../../sim/rtl').resolve()
QUANT = ROOT/'hls_parallel_quant/solution/syn/verilog'


def tool(path, name, *args):
    subprocess.run([shutil.which(name+'.bat') or name,*map(str,args)],cwd=path,check=True)


def verilog(path, folder):
    for p in folder.glob('*.dat'):
        shutil.copy(p,path/p.name)
    (path/'sources.f').write_text(''.join(p.as_posix()+'\n' for p in sorted(folder.glob('*.v'))))
    tool(path,'xvlog','-f','sources.f')


def simulate(path, snapshot, name, *flags):
    log = path/(name+'.log')
    log.unlink(missing_ok=True)
    tool(path,'xsim',snapshot,'-runall','-log',log.name,
         *(arg for flag in flags for arg in ('-testplusarg',flag)))
    return log.read_text()


def cases():
    with open(os.environ['HEVC_RACE'],'rb') as f:
        frame=f.read(416*240*3//2)
    if len(frame)!=416*240*3//2:
        raise ValueError('Incomplete 416x240 4:2:0 input')
    def crop(x,y):
        return b''.join(frame[pos:pos+64//s]
                        for offset,s in [(0,1),(99840,2),(124800,2)]
                        for j in range(64//s)
                        for pos in [offset+(y//s+j)*(416//s)+x//s])
    return {
        'synthetic': bytes(((x*7+y*5)^((x//16+y//11)*37))&255 for y in range(64) for x in range(64))
                     +bytes((i*3+(i//32)*11)&255 for i in range(2048)),
        'center': crop(176,88), 'corner': crop(0,0), 'flat': bytes([128])*6144,
    }


def pre(path):
    inputs=cases()
    (path/'luma.bin').write_bytes(b''.join(yuv[:4096] for yuv in inputs.values()))
    cpp=(ROOT/'blocks/preanalysis/pre_vectors.cpp').read_text().replace('build/pre.vec','pre.vec')
    cpp=cpp.replace('std::mt19937 rng(311);','std::ifstream in("luma.bin",std::ios::binary);')
    cpp=re.sub(r'cfg.clip([WH])=j.*?;',r'cfg.clip\1=64;',cpp)
    cpp=cpp.replace('j==0?0:j==1?51:32','32').replace('j==2?128:rng()%256','in.get()')
    (path/'pre.cpp').write_text(cpp)
    lib=ROOT/'build/ref22/lib'
    tool(path,'g++','-std=c++17','-I',MODEL/'source/Lib','pre.cpp',lib/'libEncoderLib.a',
         lib/'libCommonLib.a','-o','pre.exe')
    subprocess.run([path/'pre.exe'],cwd=path,check=True)
    verilog(path,ROOT/'hls_ctu/solution/syn/verilog')
    tool(path,'xvlog','-sv',ROOT/'blocks/preanalysis/pre_tb.sv')
    tool(path,'xelab','pre_tb','-timescale','1ns/1ps','-s','pre')
    log=simulate(path,'pre','pre')
    times=re.findall(r'PASS CTU\s+64 x\s+64 cycles\s+(\d+)',log)
    if len(times)!=len(inputs) or min(map(int,times))<=0 or int(times[-1])>=126599:
        raise ValueError('PreAnalysis mismatch')
    write_csv('pre.csv',[dict(case=k,cycles=t) for k,t in zip(inputs,times)])


PHASES=['scan','clear','prequant','prefix','levels','writeback','sdh']


def monitor():
    # Vitis subfunctions can drop ap_start before ap_done. Count the full
    # inclusive interval and reject any coincident subfunctions.
    src=(QUANT/'parallel_quant.v').read_text()
    core,=re.findall(r'parallel_quant_quantIntParallelRdoq\s+(grp_quantIntParallelRdoq_fu_\d+)\(',src)
    body=(QUANT/'parallel_quant_quantIntParallelRdoq.v').read_text()
    names=re.findall(r'wire\s+(grp_\w+_fu_\d+)_ap_start;',body)
    ids=['501_1','523_2','562_4','585_5','618_6','791_10','signBitHiding']
    if len(names)!=7 or not all(k in n for k,n in zip(ids,names)):
        raise ValueError('Check HLS loop mapping')
    sv='integer stalls_l=0,stalls_r=0;\n'
    sv+='always @(posedge clk) if(rst_n) begin\n'
    sv+='if(level_valid && !level_ready) stalls_l++;\nif(rec_valid && !rec_ready) stalls_r++;\nend\n'
    sv+='wire [6:0] busy;\n'
    display='$display("STALL %0d %0d",lane.stalls_l,lane.stalls_r);\n'
    for i,n in enumerate(names):
        net=f'dut.tq.quant.core.{core}.{n}'
        sv+=f"""bit running{i};
integer cnt{i}=0;
assign busy[{i}] = running{i} || {net}_ap_start;
always @(posedge clk) begin
    if (!rst_n) running{i}<=0;
    else if (dut.tq.quant.state == dut.tq.quant.RUN) begin
        if (busy[{i}]) cnt{i}++;
        running{i}<=busy[{i}] && !{net}_ap_done;
    end
end
"""
        display+=f'$display("LOOP {PHASES[i]} %0d",lane.cnt{i});\n'
    sv+='always @(posedge clk) if(rst_n && dut.tq.quant.state == dut.tq.quant.RUN && '
    sv+='($isunknown(busy) || !$onehot0(busy))) $fatal(1,"ambiguous loop");\n'
    tb=(ROOT/'blocks/tq/tb.sv').read_text()
    tb=tb.replace('    initial for(int j=2;j<=5;j++)',sv+'    initial for(int j=2;j<=5;j++)')
    tb=tb.replace('$display("PROFILE total_cycles',display+'$display("PROFILE total_cycles')
    return tb.replace('_ready=(cycles','_ready=$test$plusargs("OPEN") || (cycles')


def compile_trace(path):
    (path/'measured.sv').write_text(monitor())
    verilog(path,(ROOT/'../intra/work/solution/syn/verilog').resolve())
    verilog(path,QUANT)
    tool(path,'xvlog','-sv','-i',RTL/'common','-i',RTL/'cabac','-d','DIRECT_PARALLEL',
         ROOT/'parallel_axis.sv',ROOT/'build/tq_parallel.sv',RTL/'transform/hevc_transform.sv',
         RTL/'transform/hevc_dequant.sv',ROOT/'intra_tq.sv','measured.sv')
    tool(path,'xelab','tb','-timescale','1ns/1ps','-s','measured')
    compile_entropy(path)


def compile_entropy(path, buffered=False):
    units=['bac_core','cabac_tile_top','cabac_syntax','cabac_ctu','cabac_coeff','cabac_bins']
    tool(path,'xvlog','-sv','-i',RTL/'common','-i',RTL/'cabac','-i',SIM,
         *(['-d','CABAC_BUFFER_IO'] if buffered else []),
         *[RTL/'cabac'/(n+'.sv') for n in units],SIM/'tb_cabac.sv')
    tool(path,'xelab','tb_cabac','-timescale','1ns/1ps','-s','entropy')


@contextmanager
def replay(path,clip,w,h,joint=False):
    """Capture inputs, run the RTL benches in the caller, then check replay."""
    def encode(tag):
        env=dict(os.environ,EDABK_TRACE_QP='32')
        for k in ('EDABK_HW_CAPTURE','EDABK_HW_REPLAY','EDABK_CABAC_REPLAY'):
            env.pop(k,None)
        if tag=='replay':
            env['EDABK_CABAC_REPLAY']='1'
        if joint and tag!='main':
            env['EDABK_HW_'+tag.upper()]='1'
        exe=ROOT/'build'/('ref22/bin/EncApp.exe' if tag=='main' else 'trace.exe')
        subprocess.run([exe,'-c',MODEL/'cfg/encoder_intra_main.cfg','--mode=fast','-i',clip,
                        '-wdt',str(w),'-hgt',str(h),'-fr','30','-f','1','-q','32',
                        '-b',tag+'.bin','-o',tag+'.yuv'],cwd=path,env=env,check=True)
    for name in ('tu.vec','trial.out','cabac.commands','cabac.bytes'):
        (path/name).unlink(missing_ok=True)
    encode('main')
    encode('capture')
    yield
    encode('replay')
    for ext in ['bin','yuv']:
        files=[(path/(tag+'.'+ext)).read_bytes() for tag in ('main','capture','replay')]
        if not files[0] or len(set(files))!=1:
            raise ValueError(f'{w}x{h} replay mismatch '+ext)
    if os.getenv('HEVC_HM'):
        decode(path,'replay',os.environ['HEVC_HM'])


def entropy(path):
    compile_entropy(path)
    rows=[]
    for w,h in [(416,240),(832,480)]:
        clip=Path(os.environ['HEVC_RACE']).with_name(f'RaceHorses_{w}x{h}_30.yuv').resolve()
        with replay(path,clip,w,h):
            log=simulate(path,'entropy',f'frame{w}','REPLAY')
            (bins,cycles),=re.findall(r'PASS CABAC .* bins=([0-9]+) cycles=([0-9]+)',log)
            n=((w+63)//64)*((h+63)//64)
            rows.append(dict(width=w,height=h,ctus=n,bins=bins,cycles=cycles,
                             cycles_per_ctu=round(int(cycles)/n,2)))
    write_csv('entropy.csv',rows)


def cabac_profile(path, buffered=False):
    """Use the same captured commands for three deterministic service patterns."""
    compile_entropy(path,buffered)
    rows=[]
    for w,h in [(416,240),(832,480)]:
        clip=Path(os.environ['HEVC_RACE']).with_name(f'RaceHorses_{w}x{h}_30.yuv').resolve()
        n=((w+63)//64)*((h+63)//64)
        with replay(path,clip,w,h):
            for mode,flags in [('open',['CONTINUOUS']),('stall',[]),
                               ('long',['CONTINUOUS','LONG_STALL'])]:
                log=simulate(path,'entropy',f'{mode}{w}','REPLAY',*flags)
                summary,=re.findall(r'PASS CABAC (.*)',log)
                service=re.findall(r'SERVICE (init=.*)',log)[-1]
                v={k:int(x) for k,x in re.findall(r'(\w+)=(\d+)',summary+' '+service)}
                bins,cycles=v['bins'],v['cycles']
                if (not bins or bins!=v['ctx']+v['ep']+v['trm'] or
                    cycles!=bins+sum(v[k] for k in ('init','blocked','gap','syntax','drain')) or
                    (mode=='open' and v['sink']) or (mode=='long' and v['max_wait']<256)):
                    raise ValueError('Unexpected CABAC service breakdown')
                rows.append(dict(width=w,height=h,mode=mode,ctus=n,**v,
                                 bins_per_cycle=round(bins/cycles,4),cycles_per_ctu=round(cycles/n,2)))
    write_csv('cabac_buffered.csv' if buffered else 'cabac_profile.csv',rows)


def trace(path):
    compile_trace(path)
    rows,sizes=[],[]
    for case,yuv in cases().items():
        (path/'src.yuv').write_bytes(yuv)
        with replay(path,'src.yuv',64,64,joint=True):
            vec=path/'tu.vec'
            data=vec.read_text()
            count=len(re.findall('^TU ',data,re.M))
            if not count:
                raise ValueError('Empty trace')
            vec.write_text(str(count)+'\n'+data)
            log=simulate(path,'entropy',case+'_cabac','REPLAY')
            (bins,cabac),=re.findall(r'PASS CABAC .* bins=(\d+) cycles=(\d+)',log)
            for mode in (['stall','open'] if case=='synthetic' else ['stall']):
                flags=['TRIALS']+(['OPEN'] if mode=='open' else [])
                log=simulate(path,'measured',case+'_'+mode,*flags)
                if f'PASS {count} Intra' not in log:
                    raise ValueError('TU mismatch')
                total,=re.findall(r'PROFILE total_cycles=(\d+)',log)
                (sl,sr),=re.findall(r'STALL (\d+) (\d+)',log)
                loops={k:int(n) for k,n in re.findall(r'LOOP (\w+) (\d+)',log)}
                run=0
                measured_trials=0
                for size,q,t in re.findall(r'STAGES size=(\d+) quant_run=(\d+) transform_issue=(\d+)',log):
                    (n,lat),=re.findall(rf'PROFILE size={size} trials=(\d+) active_cycles=(\d+)',log)
                    measured_trials+=int(n)
                    run+=int(q)
                    sizes.append(dict(case=case,mode=mode,size=size,trials=n,cycles=lat,run=q,issue=t))
                if (measured_trials!=count or list(loops)!=PHASES or run<sum(loops.values())
                        or run>int(total) or (mode=='open' and int(sl)+int(sr))):
                    raise ValueError('Counters inconsistent')
                rows.append(dict(case=case,mode=mode,trials=count,cycles=total,run=run,
                                 **loops,other=run-sum(loops.values()),level_stalls=sl,
                                 rec_stalls=sr,bins=bins,cabac=cabac))
                if mode=='stall':
                    result=(path/'trial.out').read_bytes()
                elif result!=(path/'trial.out').read_bytes():
                    raise ValueError('Output depends on backpressure')
                print(rows[-1],flush=True)
    write_csv('trace.csv',rows)
    write_csv('sizes.csv',sizes)


def io(path):
    rows=[]
    def measure(key,times,n):
        ticks=list(map(int,times))
        if len(ticks)!=n or min(ticks)<=0:
            raise ValueError('Bad measurement '+key)
        rows.append(dict(test=key,count=n,min_cycles=min(ticks),median_cycles=median(ticks),
                         max_cycles=max(ticks),total_cycles=sum(ticks)))
    for name in ('deblock','sao','transfer'):
        verilog(path,ROOT/f'hls_{name}/solution/syn/verilog')
    # Exercise the original short block, then complete Cb/Cr and Y planes.
    cpp=(ROOT/'blocks/filters/filter_vectors.cpp').read_text().replace('build/filters.vec','filters.vec')
    cpp=cpp.replace('for(int type=', 'for(int n:{16,32,64}) for(int type=')
    cpp=cpp.replace('16,8)', 'n,n==16?8:n)').replace('y<8;', 'y<(n==16?8:n);').replace('x<16;', 'x<n;')
    (path/'vectors.cpp').write_text(cpp)
    tool(path,'g++','-std=c++17','-I',MODEL/'source/Lib','vectors.cpp',
         ROOT/'build/ref22/lib/libCommonLib.a','-o','vectors.exe')
    subprocess.run([path/'vectors.exe'],cwd=path,check=True)
    tb=(ROOT/'blocks/filters/filter_tb.sv').read_text().replace('bit clk,db,sa;',"""bit clk,db,sa;
    int cycles=0,base,w=16,h=8;
    always @(posedge clk) cycles<=cycles+1;""")
    tb=tb.replace('.w(16),.h(8)', '.w(w),.h(h)').replace('k<24;k++) begin','''k<72;k++) begin
            w=k<24?16:k<48?32:64;
            h=w==16?8:w;''')
    tb=tb.replace('i<128;', 'i<w*h;').replace('(i/16)*64+i%16','(i/w)*64+i%w')
    tb=tb.replace('24 SAO','72 SAO')
    for op in ['db','sa']:
        tb=tb.replace(f'{op}=1;',f'base=cycles; {op}=1;')
        tb=tb.replace(f'if(!{op}_ok)',f'$display("CYC {op} %0d",cycles-base); if(!{op}_ok)')
    (path/'filter_tb.sv').write_text(tb.replace('CYC sa %0d",cycles','CYC sa%0d %0d",w,cycles'))
    tb=(ROOT/'blocks/dma/dma_tb.sv').read_text().replace("put('h18,base);","int first_cycle; first_cycle=cycles; put('h18,base);")
    tb=tb.replace("get('h10,d);","get('h10,d); "+'$display("CYC dma%0d%0d %0d",dir,valid,cycles-first_cycle);')
    (path/'dma_tb.sv').write_text(tb)
    tool(path,'xvlog','-sv',ROOT/'blocks/dma/dma_status.sv')
    tool(path,'xvlog','-sv',ROOT/'blocks/filters/sao_window.sv')
    for top,marker,items in [('filter','PASS 156 DBF and 72 SAO',[('db',156),('sa16',24),('sa32',24),('sa64',24)]),
                             ('dma','PASS AXI',[('dma01',1),('dma11',1),('dma10',1)])]:
        tool(path,'xvlog','-sv',top+'_tb.sv')
        tool(path,'xelab',top+'_tb','-timescale','1ns/1ps','-s',top)
        log=simulate(path,top,top)
        if marker not in log:
            raise ValueError('Failed '+top)
        for name,n in items:
            measure(name,re.findall(rf'CYC {name} (\d+)',log),n)
    write_csv('io.csv',rows)


if __name__=='__main__':
    check_pin()
    for test in sys.argv[1:] or ['pre','trace','io','entropy']:
        folder=BASE/test
        folder.mkdir(parents=True,exist_ok=True)
        {'pre':pre,'trace':trace,'io':io,'entropy':entropy,'cabac_profile':cabac_profile,
         'cabac_buffered':lambda p: cabac_profile(p,True)}[test](folder)
