"""Compare every reconstructed byte against native HM or an HM binary in WSL."""
import os
from pathlib import Path
from subprocess import run


def decode(base, tag, decoder):
    cmd = ['wsl.exe', decoder] if os.name == 'nt' and decoder.startswith('/') else [decoder]
    output = base / (tag + '.hm.yuv')
    output.unlink(missing_ok=True)
    run([*cmd, '-b', tag + '.bin', '-o', output.name], cwd=base, check=True)
    if not output.stat().st_size or output.read_bytes() != (base / (tag + '.yuv')).read_bytes():
        raise RuntimeError('HM reconstruction mismatch at ' + str(base / tag))
    print('PASS HM', base, tag, output.stat().st_size, flush=True)


if __name__ == '__main__':
    import sys
    for stream in map(Path, sys.argv[1:]):
        decode(stream.parent, stream.stem, os.environ['HEVC_HM'])
