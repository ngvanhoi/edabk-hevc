#!/usr/bin/env python3
"""Pack verified Gen 2 CTU traces into ROMs for the on-board self-test."""
import argparse
from pathlib import Path


def pack(fields):
    word = 0
    for value, width in fields:
        if not 0 <= value < 1 << width:
            raise ValueError(f"{value} outside {width} bits")
        word = (word << width) | value
    return word


def prepare(case, out):
    # Include one of every observed combination, retaining both zero-CBF
    # and nonzero TUs. The full RDO trace is too large for a small ROM.
    configs, inputs, levels, restored = [], [], [], []
    signatures = set()
    with (case / "tq.vec").open() as vectors:
        for line in vectors:
            n, comp, qp, eff, scan, cbf, hide, skip, rot, dst, total = map(int, line.split())
            count = 1 << (2 * n)
            samples = [tuple(int(x, 16) for x in next(vectors).split()) for _ in range(count)]
            key = (n, comp, skip, dst, total != 0)
            if key in signatures:
                continue
            signatures.add(key)
            configs.append(pack([(total, 32), (n, 3), (comp, 2), (qp, 6), (eff, 6), (scan, 2),
                                 (cbf, 3), (hide, 1), (skip, 1), (rot, 1), (dst, 1)]))
            for i, (a, q, r) in enumerate(samples):
                last = int(i == count - 1) << 16
                inputs.append(a | last)
                levels.append(q | last)
                restored.append(r | last)
    commands = [int(v, 16) for v in (case / "cabac.commands").read_text().splitlines()]
    payload = [int(v, 16) for v in (case / "cabac.bytes").read_text().splitlines()]
    if (commands[0] != 32 or commands[-1] != 0xa000 or sum(v >> 8 for v in payload) != 1
            or payload[-1] >> 8 != 1 or {k[0] for k in signatures} != {2, 3, 4, 5}):
        raise ValueError("Expected a complete single-CTU Gen 2 trace at QP 32")
    out.mkdir(parents=True, exist_ok=True)
    with (out / "bist_sizes.svh").open("w") as header:
        for name, width, words in (("config", 58, configs), ("source", 17, inputs),
                                   ("level", 17, levels), ("residual", 17, restored),
                                   ("command", 64, commands), ("payload", 9, payload)):
            if not words or any(not 0 <= v < 1 << width for v in words):
                raise ValueError(f"Invalid {name} trace")
            header.write(f"localparam int {name.upper()}_WORDS = {len(words)};\n")
            with (out / f"{name}.mem").open("w") as stream:
                for value in words:
                    stream.write(f"{value:0{(width + 3) // 4}x}\n")
            print(f"{name}: {len(words)} words of {width} bits")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path, help="replay-64x64-qp32 directory from sim/rtl/run.py")
    parser.add_argument("out", type=Path, help="build directory for ROMs and Vivado")
    options = parser.parse_args()
    prepare(options.case, options.out)
