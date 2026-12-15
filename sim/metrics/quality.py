#!/usr/bin/env python3
"""Compare All-Intra reconstructions at equal log-VMAF, log-SSIM and PSNR-Y."""
import argparse
import json
import math
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from scipy.interpolate import Akima1DInterpolator

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "test"))
from benchmark_edabk import (DEFAULT_CFG, DEFAULT_ENCODER, file_sha256, files_equal,
                             parse_bench_stats, verify_hm_decode, verify_rec_size)

MODEL = "vmaf_v0.6.1"
TILES = ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--LFCrossTileBoundaryFlag=0"]
SLICES = TILES + ["--SliceMode=3", "--SliceArgument=1", "--LFCrossSliceBoundaryFlag=0"]
CONFIGS = {
    "exact": [],
    "fast": [],
    "fast-2x1": TILES,
    "fast-2x1-slices": SLICES,
    "fast-2x1-slices-no-sao": SLICES + ["--SAO=0"],
    "fast-2x1-slices-no-ts": SLICES + ["--TransformSkip=0"],
    "fast-2x1-slices-no-sao-no-ts": SLICES + ["--SAO=0", "--TransformSkip=0"],
}
QUALITY = ("vmaf", "float_ssim", "psnr_y")


def bd_rate(anchor, candidate, metric):
    """Integrate log bitrate only over the shared quality range. None means undefined."""
    curves = []
    peak = {"vmaf": 100.0, "float_ssim": 1.0}.get(metric)
    for rows in (anchor, candidate):
        x, y = [], []
        for row in sorted(rows, key=lambda r: r["kbps"]):
            q, rate = row[metric], row["kbps"]
            if not math.isfinite(q) or not math.isfinite(rate) or rate <= 0 or (peak and q >= peak):
                return None
            x.append(-10 * math.log10(1 - q / peak) if peak else q)
            y.append(math.log(rate))
        if len(x) < 4 or any(a >= b for seq in (x, y) for a, b in zip(seq, seq[1:])):
            return None
        curves.append(Akima1DInterpolator(x, y))
    lo = max(c.x[0] for c in curves)
    hi = min(c.x[-1] for c in curves)
    if hi <= lo:
        return None
    ref, test = (c.integrate(lo, hi) for c in curves)
    return 100 * math.expm1((test - ref) / (hi - lo))


def measure(args, name, qp):
    print(f"{args.clip.name} {name} QP {qp}", file=sys.stderr, flush=True)
    mode = "exact" if name == "exact" else "fast"
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        bs, rec, scores = work / "out.hevc", work / "rec.yuv", work / "metrics.json"
        options = ["-c", DEFAULT_CFG, "-i", args.clip, "-wdt", str(args.width), "-hgt", str(args.height),
                   "-fr", str(args.fps), "-f", str(args.frames), "-q", str(qp), f"--mode={mode}",
                   "--ConformanceWindowMode=1", *CONFIGS[name]]
        subprocess.run([args.encoder, *options, "-b", bs, "-o", rec], check=True, stdout=subprocess.DEVNULL)
        stats = {}
        if args.stats_encoder and qp == 32:
            stats_bs = work / "stats.hevc"
            stdout = subprocess.check_output([args.stats_encoder, *options, "-b", stats_bs, "-o", ""], text=True)
            counters = parse_bench_stats(stdout)
            if not counters or not files_equal(bs, stats_bs):
                raise ValueError(f"Missing counters or different stats bitstream for {name} QP 32")
            stats["hw_stats"] = counters
        verify_rec_size(rec, args.width, args.height, args.frames, name)
        if args.hm_decoder:
            verify_hm_decode(args.hm_decoder, bs, rec, work / "dec.yuv")
        subprocess.run([args.vmaf, "-r", args.clip, "-d", rec, "-w", str(args.width), "-h",
                        str(args.height), "-p", "420", "-b", "8", "-m", f"version={MODEL}",
                        "--feature", "float_ssim", "--feature", "psnr", "--threads", "1",
                        "--json", "-o", scores], check=True, stdout=subprocess.DEVNULL)
        report = json.loads(scores.read_text())
        if len(report["frames"]) != args.frames:
            raise ValueError(f"Unexpected VMAF frame count for {name} QP {qp}")
        size = bs.stat().st_size
        if size <= 0:
            raise ValueError(f"Empty bitstream for {name} QP {qp}")
        return {**stats, "qp": qp, "bytes": size, "kbps": size * 8 * args.fps / (1000 * args.frames),
                **{m: report["pooled_metrics"][m]["mean"] for m in (*QUALITY, "psnr_cb", "psnr_cr")}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clip", type=Path, help="Raw planar YUV420p 8-bit, all frames")
    parser.add_argument("--width", required=True, type=int)
    parser.add_argument("--height", required=True, type=int)
    parser.add_argument("--fps", required=True, type=int)
    parser.add_argument("--encoder", type=Path, default=DEFAULT_ENCODER)
    parser.add_argument("--stats-encoder", type=Path, help="Separate counter-enabled build, QP 32 only")
    parser.add_argument("--hm-decoder", type=Path, help="Verify every decoded frame byte for byte")
    parser.add_argument("--vmaf", default="vmaf", help="Netflix libvmaf CLI")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--qps", type=int, nargs="+", default=[22, 27, 32, 37])
    parser.add_argument("--configs", nargs="+", choices=CONFIGS, default=["exact", "fast"],
                        help="First config is the BD-rate anchor")
    args = parser.parse_args()
    if min(args.width, args.height, args.fps, args.jobs) <= 0 or args.width % 2 or args.height % 2:
        parser.error("Expected positive even dimensions, positive FPS and at least one worker")
    args.frames, remainder = divmod(args.clip.stat().st_size, args.width * args.height * 3 // 2)
    if remainder or not args.frames:
        parser.error("Input must contain complete frames")
    if len(args.qps) != len(set(args.qps)) or len(args.qps) < 4 or not all(0 <= q <= 51 for q in args.qps):
        parser.error("Expected >=4 unique QPs in 0..51")
    if args.stats_encoder and 32 not in args.qps:
        parser.error("--stats-encoder requires QP 32")
    if len(args.configs) != len(set(args.configs)) or len(args.configs) < 2:
        parser.error("Expected at least two distinct configurations")
    version = subprocess.check_output([args.vmaf, "--version"], text=True, stderr=subprocess.STDOUT).strip()
    digest = file_sha256(args.clip)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = {name: [pool.submit(measure, args, name, qp) for qp in args.qps] for name in args.configs}
        results = {name: [job.result() for job in jobs] for name, jobs in tasks.items()}
    anchor = args.configs[0]
    deltas = {name: {m: bd_rate(results[anchor], results[name], m) for m in QUALITY}
              for name in args.configs[1:]}
    # Direct pairwise changes cannot be inferred by subtracting two BD-rates.
    adjacent = {test: {"vs": ref, **{m: bd_rate(results[ref], results[test], m) for m in QUALITY}}
                for ref, test in zip(args.configs[1:], args.configs[2:])}
    print(json.dumps({"clip": args.clip.name, "sha256": digest, "width": args.width, "height": args.height,
                      "fps": args.fps, "frames": args.frames, "vmaf_version": version, "model": MODEL,
                      "hm_verified": bool(args.hm_decoder), "results": results, "anchor": anchor,
                      "bd_rate_pct": deltas, "adjacent_bd_rate_pct": adjacent}, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
