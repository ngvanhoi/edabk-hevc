#!/usr/bin/env python3
"""Generate the RTL lookup tables from a pinned Golden Model checkout."""

import argparse
import re
from pathlib import Path


def initializer(source, name):
    return re.search(rf"\b{name}\[[^=]+?=\s*\{{(.*?)\n\}};", source, re.S)[1]


def numbers(source):
    return [int(n) for n in re.findall(r"\b\d+\b", source)]


def generate(model):
    common = model / "source/Lib/CommonLib"
    contexts = (common / "Contexts.cpp").read_text()
    tables = (common / "ContextTables.h").read_text()
    macros = dict(re.findall(r"^#define[ \t]+(\w+)[ \t]+([^\n]+)", tables, re.M))
    init = []
    groups = []
    for name in re.findall(r"initContextSet\(\*this,\s*[^,]+,\s*qp,\s*(INIT_\w+)\[sliceType\]\)", contexts):
        rows = re.findall(r"\{([^{}]+)\}", initializer(tables, name))
        if len(rows) != 3:
            raise ValueError(f"Unexpected slice table dimensions for {name}")
        # I_SLICE, with named groups and CNU substituted just as in C++.
        row = re.sub(r"\b[A-Z_]\w*\b", lambda m: macros[m[0]], rows[2])
        values = numbers(row.replace("CNU", macros["CNU"]))
        groups.append((len(init), len(values)))
        init.extend(values)
    lps = numbers(initializer(contexts, "s_lpsTable"))
    next_lps = numbers(initializer(contexts, "s_nextStateLps"))
    if len(init) != 202 or len(lps) != 256 or len(next_lps) != 128:
        raise ValueError("CABAC table dimensions differ from Gen 1")
    lines = ["// Generated from gen1-golden-model by sim/golden/cabac_tables.py.",
             "function automatic logic [7:0] init_value(input logic [7:0] ctx);",
             "    case (ctx)"]
    lines.extend(f"        8'd{i}: init_value = 8'd{v};" for i, v in enumerate(init) if v != 154)
    lines.extend(["        default: init_value = 8'd154;", "    endcase", "endfunction", "",
                  "function automatic logic [38:0] lps_entry(input logic [5:0] state);",
                  "    case (state)"])
    for i in range(64):
        word = "".join(f"{b:02x}" for b in reversed(lps[4*i:4*i+4]))
        lines.append(f"        6'd{i}: lps_entry = {{7'd{next_lps[2*i]}, 32'h{word}}};")
    lines.extend(["        default: lps_entry = '0;", "    endcase", "endfunction", ""])
    group_lines = [lines[0], "function automatic logic [13:0] ctx_group(input logic [4:0] group_id);",
                   "    case (group_id)"]
    group_lines.extend(f"        5'd{i}: ctx_group = {{6'd{size}, 8'd{base}}};"
                       for i, (base, size) in enumerate(groups))
    group_lines.extend(["        default: ctx_group = '0;", "    endcase", "endfunction", ""])
    return "\n".join(lines), "\n".join(group_lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    for name, contents in zip(("cabac_tables.svh", "cabac_groups.svh"), generate(args.model)):
        path = args.output / name
        if args.check:
            if path.read_text() != contents:
                parser.exit(1, f"{path}: contents differ from Golden Model\n")
        else:
            path.write_text(contents)


if __name__ == "__main__":
    main()
