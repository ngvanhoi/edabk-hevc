"""Drive the preanalysis and bin-level CABAC XSim benches from EV01 binary data."""
from pathlib import Path
import json
import shutil
import struct
import subprocess as sp
from golden import check, digest, pins

def records(folder,version,block):
    path=folder/(block+'.ev')
    manifest=json.loads((folder/'manifest.json').read_text())
    if digest(path)!=manifest['blocks'][block]['sha256']:
        raise ValueError('bad digest: '+str(path))
    check(path,version)
    with path.open('rb') as f:
        f.seek(44)
        while raw:=f.read(8):
            t,n=struct.unpack('<II',raw)
            yield t,memoryview(f.read(n*4)).cast('I')

def simulate(folder,snapshot,log,expected):
    sp.run([shutil.which('xsim.bat') or 'xsim',snapshot,'-runall','-log',log],cwd=folder,check=True)
    result=(folder/log).read_text()
    if expected not in result or 'Fatal:' in result or 'ERROR:' in result:
        raise RuntimeError('simulation failed '+log)

def main():
    base=Path('build')
    pre=[]
    for v in pins:
        case=base/('vectors'+v)/'66x66-q22-t1'
        pre.append(list(records(case,v,'pre')))
        cab=base/'cabac'
        for t,data in records(case,v,'cabac'):
            if t==60:
                words=data.cast('B').cast('Q')
                name='cabac.commands'
            elif t==61:
                words=data
                name='cabac.bytes'
            else:
                raise ValueError(t)
            (cab/name).write_text(''.join(f'{x:x}\n' for x in words))
        simulate(cab,'entropy','ev'+v+'.log','PASS CABAC packets=')
    if [len(p) for p in pre]!=[4,4]:
        raise ValueError('expected four CTUs')
    with (base/'pre.vec').open('w') as out:
        for i,((t,a),(u,b)) in enumerate(zip(*pre)):
            _,w,h,qp,stride=b[:5]
            if (w,h)!=[(64,64),(8,64),(64,8),(8,8)][i] or t!=u or a!=b[:-256]:
                raise ValueError('Gen 2.1 and 2.2 preanalysis disagree')
            print(w,h,qp,file=out)
            for row in range(64):
                start=5+row*w
                vals=list(b[start:start+w]) if row<h else []
                print(*(vals+[0]*(64-len(vals))),file=out)
            print(*b[5+w*h:],file=out)
    simulate(base,'pre','evpre.log','PASS CTU')
    if (base/'evpre.log').read_text().count('PASS CTU')!=4:
        raise RuntimeError('incomplete preanalysis replay')

if __name__=='__main__':
    main()
