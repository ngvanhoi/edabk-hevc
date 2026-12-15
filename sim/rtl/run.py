#!/usr/bin/env python3
"""Run the FPGA block regressions against an unmodified Golden Model export."""

import argparse
import hashlib
import os
import re
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
GOLDEN = ROOT / "sim/golden"
GEN1 = "gen1-golden-model"
GEN2 = "gen2-all-intra-ip"
SOURCES = {
    "cabac": ["rtl/cabac/bac_core.sv", "rtl/cabac/cabac_tile_top.sv", "rtl/cabac/cabac_syntax.sv",
              "rtl/cabac/cabac_ctu.sv", "rtl/cabac/cabac_coeff.sv", "rtl/cabac/cabac_bins.sv"],
    "quant": ["rtl/transform/hevc_quant_rdoq.sv"],
    "escape": ["rtl/cabac/hevc_rbsp_escape.sv"],
    "transform": ["rtl/transform/hevc_transform.sv", "rtl/transform/hevc_dequant.sv"],
}
SOURCES["tq"] = [*SOURCES["transform"], *SOURCES["quant"], "rtl/transform/hevc_tq_top.sv"]


def run(args, cwd=ROOT, **kwargs):
    return subprocess.run([str(arg) for arg in args], cwd=cwd, check=True, **kwargs)


def export_model(build, jobs, tag=GEN1):
    source = build / "source"
    source.mkdir(exist_ok=True)
    stamp = source / ".golden-commit"
    rev = run(["git", "rev-parse", f"{tag}^{{commit}}"], capture_output=True, text=True).stdout.strip()
    print(f"Golden Model {tag} at {rev}", flush=True)
    if not stamp.exists():
        with subprocess.Popen(["git", "archive", rev], cwd=ROOT, stdout=subprocess.PIPE) as git:
            run(["tar", "-xf", "-", "-C", source], stdin=git.stdout)
            if git.wait() != 0:
                raise RuntimeError(f"Could not export {tag}")
        stamp.write_text(rev + "\n")
    if stamp.read_text().strip() != rev:
        raise RuntimeError(f"Golden tag changed. Use a new build directory for {rev}.")
    run(["cmake", "-S", source, "-B", build / "model", "-DCMAKE_BUILD_TYPE=Release"])
    run(["cmake", "--build", build / "model", "-j", jobs])
    return source, build / "model/lib"


def build_xsim(sim, names):
    files = list(dict.fromkeys(ROOT / path for name in names for path in [*SOURCES[name], f"sim/rtl/tb_{name}.sv"]))
    run(["xvlog", "--sv", "-i", ROOT / "rtl/cabac", "-i", ROOT / "rtl/transform", "-i", ROOT / "rtl/common", "-i", ROOT / "sim/rtl", *files], cwd=sim)
    for name in names:
        run(["xelab", "--timescale", "1ns/1ps", f"tb_{name}", "-s", f"test_{name}"], cwd=sim)


def build_verilator(sim, names, jobs):
    for name in names:
        top = f"tb_{name}"
        run(["verilator", "--binary", "--timing", "-j", jobs, "--top-module", top,
             "--Mdir", sim / name, "-Irtl/cabac", "-Irtl/common", "-Irtl/transform", "-Isim/rtl",
             f"sim/rtl/{top}.sv", *SOURCES[name]])


def simulate(simulator, sim, case, name, seed, replay=False, tus=None):
    log = case / f"{simulator}-{name}-{seed}.log"
    if simulator == "verilator":
        command = [sim / name / f"Vtb_{name}", f"+SEED={seed}"]
        if replay:
            command.append("+REPLAY")
    else:
        command = ["xsim", f"test_{name}", "-xsimdir", sim, "-runall", "-testplusarg", f"SEED={seed}",
                   "-log", log]
        if replay:
            command += ["-testplusarg", "REPLAY"]
    if tus is not None:
        arg = f"TUS={tus}"
        command += ["+" + arg] if simulator == "verilator" else ["-testplusarg", arg]
    try:
        result = run(command, cwd=case, capture_output=True, text=True).stdout
    except subprocess.CalledProcessError as error:
        log.write_text(error.stdout + error.stderr)
        raise RuntimeError(f"{name} failed in {case}:\n{error.stdout}\n{error.stderr}") from error
    if simulator == "verilator":
        log.write_text(result)
    lines = [line for line in result.splitlines() if line.startswith(("PASS ", "DCT N=", "RDOQ cfg"))]
    if not any(line.startswith("PASS ") for line in lines):
        raise RuntimeError(f"{name} did not pass in {case}:\n{result}")
    print("\n".join(lines), flush=True)


def replace_once(text, pattern, replacement):
    changed, count = re.subn(pattern, replacement, text)
    if count != 1:
        raise RuntimeError(f"Pinned Golden Model changed at trace point {pattern}")
    return changed


def trace_tq(lib, build):
    # Instrument only the private export, leaving the reference encode untouched.
    flat = (lib / "EncoderLib/FlatEncCu.cpp").read_text()
    flat = replace_once(flat, r'#include "FlatEncCu.h"', '#include "FlatEncCu.h"\n#include "tq_trace.h"')
    flat = replace_once(flat, r"(  m_trQuant.forwardBlockFixedPoint\([^;]+;[\s\S]*?zeroTuBlock\(coefficients, resiBuf\);\n  })",
                        r"""  if (TuTrace::replay(coefficients, resiBuf, uiAbsSum))
  {
    cbfOut = (uiAbsSum > 0);
  }
  else
  {
    TuTrace inputs(resiBuf);
\1
    inputs.write(quantParams, slice.sliceQp, cQP.Qp, uiAbsSum, coefficients, resiBuf);
  }""")
    cpp = build / "trace_flat_enc_cu.cpp"
    cpp.write_text(flat)
    return cpp


def gen_trace_encoder(source, libraries, build, *, joint=False):
    lib = source / "source/Lib"
    extra_units = [trace_tq(lib, build)] if joint else []
    traces = (lib / "EncoderLib/EncLib.cpp").read_text()
    traces = replace_once(traces, r'#include "BinEncoder.h"', '#include "cabac_trace.h"\n#include "cabac_replay.h"')
    traces = replace_once(traces, r"\bBinEncoder\s+binEncoder;", "CabacTraceEncoder binEncoder;")
    if (lib / "EncoderLib/CtuStreamPipeline.cpp").exists():
        # In Gen 2 replay at byte alignment, before the encoder calculates
        # each tile's entry point including emulation prevention bytes.
        enc_slice = (lib / "EncoderLib/EncSlice.cpp").read_text()
        enc_slice = replace_once(enc_slice, r"(    substreams\[uiSubStrm\].writeByteAlignment\(\);)",
                                 r"\1\n    replayCabac(substreams[uiSubStrm]);")
        enc_cpp = build / "trace_enc_slice.cpp"
        enc_cpp.write_text('#include "cabac_replay.h"\n' + enc_slice)
        extra_units.append(enc_cpp)
    else:
        traces = replace_once(traces, r"(  vlc.codeSliceHeader\(slice\);\n  vlc.writeByteAlignment\(\);)",
                              r"\1\n  replayCabac(substream);")
    cpp = build / "trace_enc_lib.cpp"
    cpp.write_text(traces)
    writer = (lib / "EncoderLib/CABACWriter.cpp").read_text()
    writer = replace_once(writer, r'#include "CABACWriter.h"', '#include "CABACWriter.h"\n#include "ctu_trace.h"')
    writer = replace_once(writer, r"(  auto splitFlag = )",
                          r"  CabacSyntaxTrace syntax(m_binEncoder);\n"
                          r"  if (syntax) traceCtu(syntax, pcs, ctuAddr, sliceStartTsAddr, tileIdx, isLastCtuInSegment,\n"
                          r"                       cfg.useTransformSkip, cfg.log2MaxTransformSkipBlockSize, cfg.signDataHidingEnabled);\n\1")
    writer = replace_once(writer, r"(  bool isLeftMerge  = false;)",
                          r"  CabacSyntaxTrace syntax(m_binEncoder);\n"
                          r"  if (syntax) traceSao(syntax, saoBlkParam, sliceEnabled, leftMergeAvail, aboveMergeAvail, onlyEstMergeInfo);\n\1")
    writer_cpp = build / "trace_cabac_writer.cpp"
    writer_cpp.write_text(writer)
    app = source / "source/App/EncApp"
    encoder = build / "trace_encoder"
    run(["c++", "-std=c++17", "-O2", "-DNDEBUG", "-I", lib, "-I", lib / "EncoderLib", "-I", lib / "CommonLib", "-I", GOLDEN,
         cpp, writer_cpp, *extra_units, app / "main.cpp", app / "EncAppCfg.cpp", app / "YuvIO.cpp", "-L", libraries,
         "-lEncoderLib", "-lCommonLib", "-o", encoder])
    return encoder


def make_yuv(width, height):
    return (bytes(((x * 7 + y * 5) ^ (((x // 16) + (y // 11)) * 37)) & 255
                  for y in range(height) for x in range(width)) +
            bytes((i * 3 + (i // (width // 2)) * 11) & 255 for i in range(width * height // 2)))


def validate_commands(case, packets):
    # Only CTU syntax and control commands may enter the frame tests.
    # Check counts as well, so an old RBSP cannot mask a missing tile.
    kinds = set()
    started = finished = 0
    with (case / "cabac.commands").open() as commands:
        for line in commands:
            word = int(line, 16)
            kinds.add(word >> 60)
            if word >> 60 < 6 and not (word <= 51 or word in (0x6000, 0x6100, 0xa000)):
                raise RuntimeError(f"Unexpected low-level command in {case.name}")
            started += word <= 51
            finished += word == 0xa000
    if not {7, 8, 9, 10, 11} <= kinds or started != packets or finished != packets:
        raise RuntimeError(f"Incomplete CTU syntax or wrong substream count in {case.name}")


def replay_frames(args, sim, source, libraries, build):
    joint = "tq" in args.blocks and args.golden == GEN2
    encoder = gen_trace_encoder(source, libraries, build, joint=joint)
    # Width, height, QP, tile grid, independent slice per tile.
    cases = [(66, 66, 0, 1, 1, False), (128, 128, 22, 1, 1, False),
             (416, 240, 37, 1, 1, False), (128, 128, 51, 1, 1, False)]
    if joint:
        cases.insert(0, (64, 64, 32, 1, 1, False))
    if args.golden == GEN2:
        cases += [(512, 256, 32, 2, 1, False), (514, 258, 27, 2, 2, True)]
    if args.yuv_720p:
        cases.append((1280, 720, 32, 2, 1, True))
    for width, height, qp, cols, rows, sliced in cases:
        real = width == 1280
        with_tq = joint and (width == 64 or (real and args.joint_720p))
        label = f"{width}x{height}-qp{qp}"
        if cols > 1:
            label += f"-t{cols}x{rows}" + ("-slices" if sliced else "")
        if real and args.profile_720p != "standard":
            label += "-" + args.profile_720p
        case = build / f"replay-{label}"
        case.mkdir(exist_ok=True)
        if real:
            with args.yuv_720p.open("rb") as video:
                frame = video.read(width * height * 3 // 2)
            if len(frame) != width * height * 3 // 2:
                raise ValueError("Expected a complete 720p YUV420p8 frame")
        else:
            frame = make_yuv(width, height)
        (case / "source.yuv").write_bytes(frame)
        env = dict(os.environ, EDABK_TRACE_QP=str(qp))
        for key in ("EDABK_CABAC_REPLAY", "EDABK_TQ_TRACE", "EDABK_TQ_REPLAY"):
            env.pop(key, None)
        params = ["-c", source / "cfg/encoder_intra_main.cfg", "--mode=fast", "-i", "source.yuv",
                  "-wdt", width, "-hgt", height, "--ConformanceWindowMode=1", "-fr", 30, "-f", 1, "-q", qp]
        if real and args.profile_720p != "standard":
            params += ["-c", ROOT / "fpga/zcu104/fast-2x1.cfg"]
            if args.profile_720p == "fast-2x1-no-sao":
                params.append("--SAO=0")
        elif cols > 1:
            params += ["--TileUniformSpacing=1", f"--NumTileColumnsMinus1={cols-1}",
                       f"--NumTileRowsMinus1={rows-1}", "--LFCrossTileBoundaryFlag=0", "--WaveFrontSynchro=0"]
            if sliced:
                params += ["--SliceMode=3", "--SliceArgument=1", "--LFCrossSliceBoundaryFlag=0"]

        def encode(binary, name, **flags):
            run([binary, *params, "-b", f"{name}.hevc", "-o", f"{name}.yuv"], cwd=case,
                env=dict(env, **flags), stdout=subprocess.DEVNULL)
            for ext in ("hevc", "yuv"):
                ref = (case / f"reference.{ext}").read_bytes()
                if not ref or ref != (case / f"{name}.{ext}").read_bytes():
                    raise RuntimeError(f"{name}.{ext} differs from reference in {label}")

        encode(build / "model/bin/EncApp", "reference")
        if with_tq:
            (case / "tq.vec").unlink(missing_ok=True)
            encode(encoder, "trace", EDABK_TQ_TRACE="1")
            with (case / "tq.vec").open() as vectors:
                tus = sum(len(line.split()) == 11 for line in vectors)
            if not tus:
                raise RuntimeError("Missing TQ trace")
        else:
            encode(encoder, "trace")
        for seed in args.seeds:
            flags = {}
            if with_tq:
                (case / "rtl.tq").unlink(missing_ok=True)
                simulate(args.simulator, sim, case, "tq", seed, replay=True, tus=tus)
                flags["EDABK_TQ_REPLAY"] = "1"
                # Re-run mode decisions on RTL outputs to produce the actual
                # syntax consumed by the CABAC testbench.
                encode(encoder, "tq", **flags)
            validate_commands(case, cols * rows)
            for packet in range(cols * rows):
                (case / f"rtl.{packet}.rbsp").unlink(missing_ok=True)
            simulate(args.simulator, sim, case, "cabac", seed, replay=True)
            encode(encoder, "rtl", EDABK_CABAC_REPLAY="1", **flags)
            if args.hm_decoder:
                (case / "decoded.yuv").unlink(missing_ok=True)
                run([args.hm_decoder, "-b", "rtl.hevc", "-o", "decoded.yuv"], cwd=case, stdout=subprocess.DEVNULL)
                if (case / "decoded.yuv").read_bytes() != (case / "reference.yuv").read_bytes():
                    raise RuntimeError(f"HM reconstruction differs at {label}")
        check = "HM" if args.hm_decoder else "Annex-B"
        path = "TQ+CABAC" if with_tq else "CABAC"
        print(f"PASS {check} {path} replay {label} ({len(args.seeds)} runs)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build-fpga-check")
    parser.add_argument("--golden", choices=(GEN1, GEN2), default=GEN1,
                        help="Gen 2 also checks tiles and, with tq + cabac, joint CTU replay")
    parser.add_argument("--yuv-720p", type=Path, help="Also test the first frame of a 1280x720 YUV420p8 file")
    parser.add_argument("--joint-720p", action="store_true",
                        help="Replay every 720p RDO candidate through RTL (slow, prefer Verilator and seed 0)")
    parser.add_argument("--profile-720p", choices=("standard", "fast-2x1", "fast-2x1-no-sao"), default="standard",
                        help="Choose standard two-slice replay or a ZCU104 profile for the optional real frame")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--simulator", choices=("xsim", "verilator"), default="xsim")
    parser.add_argument("--seeds", type=int, nargs="+", default=[0, 17, 2026])
    parser.add_argument("--hm-decoder", type=lambda path: Path(path).resolve())
    parser.add_argument("--blocks", nargs="+", choices=SOURCES, default=list(SOURCES))
    args = parser.parse_args()
    if args.hm_decoder and "cabac" not in args.blocks:
        parser.error("--hm-decoder requires cabac in --blocks")
    if args.yuv_720p and (args.golden != GEN2 or "cabac" not in args.blocks):
        parser.error("--yuv-720p requires --golden gen2-all-intra-ip and cabac in --blocks")
    if args.joint_720p and ("tq" not in args.blocks or not args.yuv_720p):
        parser.error("--joint-720p requires --yuv-720p and tq in --blocks")
    if args.profile_720p != "standard" and not args.yuv_720p:
        parser.error("--profile-720p requires --yuv-720p")
    build = args.build.resolve()
    build.mkdir(parents=True, exist_ok=True)
    source, libraries = export_model(build, args.jobs, args.golden)
    run(["python3", GOLDEN / "cabac_tables.py", source, ROOT / "rtl/cabac", "--check"])
    run(["python3", GOLDEN / "coeff_tables.py", source, ROOT / "rtl/common/coeff_tables.svh", "--check"])
    vectors = build / "gen_vectors"
    run(["c++", "-std=c++17", "-O2", "-I", source / "source/Lib", GOLDEN / "gen_vectors.cpp",
         "-L", libraries, "-lEncoderLib", "-lCommonLib", "-o", vectors])
    # Reusing compiled libraries after changing the set/order of tops can
    # hang xvlog. Keep each compilation isolated and retain the per-case logs.
    with tempfile.TemporaryDirectory(prefix=f"{args.simulator}-", dir=build) as workspace:
        regress(args, build, source, libraries, vectors, Path(workspace))


def regress(args, build, source, libraries, vectors, sim):
    if args.simulator == "verilator":
        build_verilator(sim, args.blocks, args.jobs)
    else:
        build_xsim(sim, args.blocks)
    for seed in args.seeds:
        case = build / f"seed-{seed}"
        case.mkdir(exist_ok=True)
        run([vectors, seed], cwd=case)
        files = sorted(case.glob("*.vec")) + [case / "cabac.commands", case / "cabac.bytes", case / "escape.bytes", case / "escape.input"]
        first_hashes = [hashlib.sha256(path.read_bytes()).digest() for path in files]
        run([vectors, seed], cwd=case, stdout=subprocess.DEVNULL)
        if [hashlib.sha256(path.read_bytes()).digest() for path in files] != first_hashes:
            raise RuntimeError(f"Golden vectors failed to reproduce for seed {seed}")
        for name in args.blocks:
            simulate(args.simulator, sim, case, name, seed)
    if "cabac" in args.blocks:
        if not args.hm_decoder:
            print("HM decode skipped. Pass --hm-decoder to check reconstructed frames.")
        replay_frames(args, sim, source, libraries, build)


if __name__ == "__main__":
    main()
