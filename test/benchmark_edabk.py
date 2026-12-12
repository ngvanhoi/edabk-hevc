#!/usr/bin/env python3
"""
Standardized All-Intra Benchmark for edabk-hevc (Issue #8).

Measures on real YUV sequences from datasets/manifest.json:
  - Wall-clock encode time (s), FPS, Peak RSS (MiB)
  - Bitrate (kbps @ clip fps), Y-PSNR (dB), YUV-PSNR (dB)
  - Bjøntegaard BD-rate Y & YUV (%) relative to edabk-hevc exact baseline over QP 22, 27, 32, 37
  - Fair comparison against libx265 (--tune psnr, aq-mode=0, ipratio=1.0, keyint=1, info=0)
  - Optional FPGA hardware-load counters (TU_calls/CTU, RDOQ_calls/CTU, CABAC_est_calls/CTU)
    collected from a separate EDABK_ENABLE_BENCH_COUNTERS=ON binary so Release timing is clean.
"""

import argparse
import json
import math
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

EDABK_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_MANIFEST = EDABK_ROOT.parent / "datasets/manifest.json"
DEFAULT_ENCODER = EDABK_ROOT / "build/bin/EncApp"
DEFAULT_CFG = EDABK_ROOT / "cfg/encoder_intra_main.cfg"
HAS_GNU_TIME = Path("/usr/bin/time").is_file()

BENCH_STATS_RE = re.compile(
    r"BenchStats:\s+CTUs=(\d+)\s+TU_calls=(\d+)\s+TU_calls/CTU=([0-9.]+)\s+"
    r"(?:max_TU_calls/CTU=(\d+)\s+)?"
    r"RDOQ_calls=(\d+)\s+RDOQ_calls/CTU=([0-9.]+)\s+"
    r"CABAC_est_calls=(\d+)\s+CABAC_est_calls/CTU=([0-9.]+)\s+"
    r"CABAC_estBit_calls=(\d+)\s+CABAC_estBit_calls/CTU=([0-9.]+)"
)


def find_default_hm_decoder() -> str:
    env_val = os.environ.get("HM_DECODER", "")
    if env_val and os.path.isfile(env_val):
        return env_val
    for cand in (
        EDABK_ROOT.parent / "HM/bin/TAppDecoderStatic",
        EDABK_ROOT.parent / "HEVC_reference_software/bin/TAppDecoderStatic",
    ):
        if cand.is_file():
            return str(cand)
    return ""


def get_git_commit() -> str:
    try:
        p = subprocess.run(["git", "-C", str(EDABK_ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True, timeout=5)
        if p.returncode == 0 and p.stdout.strip():
            return p.stdout.strip()
    except Exception:
        pass
    return "unknown"


def get_compiler_version() -> str:
    cxx = os.environ.get("CXX", "")
    if not cxx:
        cache_path = EDABK_ROOT / "build/CMakeCache.txt"
        if cache_path.is_file():
            for line in cache_path.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith("CMAKE_CXX_COMPILER:FILEPATH="):
                    cxx = line.split("=", 1)[1].strip()
                    break
    for cand in ([cxx] if cxx else []) + ["c++", "g++", "clang++"]:
        try:
            p = subprocess.run([cand, "--version"], capture_output=True, text=True, timeout=5)
            if p.returncode == 0 and p.stdout.strip():
                return p.stdout.strip().splitlines()[0]
        except Exception:
            continue
    return "unknown"


def run_timed(cmd, cwd: Path):
    if HAS_GNU_TIME:
        tfile = cwd / "gnu_time.txt"
        full = ["/usr/bin/time", "-f", "%e %M", "-o", str(tfile)] + [str(x) for x in cmd]
        t0 = time.perf_counter()
        p = subprocess.run(full, cwd=str(cwd), capture_output=True, text=True, timeout=1800)
        wall = time.perf_counter() - t0
        if p.returncode != 0:
            raise RuntimeError(f"Command failed rc={p.returncode}: {' '.join(map(str, cmd))}\n{p.stderr}")
        parts = tfile.read_text(encoding="utf-8").strip().split()
        elapsed = float(parts[0]) if len(parts) >= 1 else wall
        peak_mib = (int(parts[1]) / 1024.0) if len(parts) >= 2 else 0.0
        return elapsed, peak_mib, p.stdout
    t0 = time.perf_counter()
    p = subprocess.run([str(x) for x in cmd], cwd=str(cwd), capture_output=True, text=True, timeout=1800)
    elapsed = time.perf_counter() - t0
    if p.returncode != 0:
        raise RuntimeError(f"Command failed rc={p.returncode}: {' '.join(map(str, cmd))}\n{p.stderr}")
    return elapsed, 0.0, p.stdout


def decode_hevc(bs_path: Path, dec_yuv: Path):
    subprocess.run(
        ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", "-i", str(bs_path), "-pix_fmt", "yuv420p", str(dec_yuv)],
        check=True,
    )


def compute_psnr(orig_yuv: Path, rec_yuv: Path, w: int, h: int):
    cmd = [
        "ffmpeg", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(rec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(orig_yuv),
        "-lavfi", "psnr", "-f", "null", "-",
    ]
    p = subprocess.run(cmd, capture_output=True, text=True, check=True)
    y_psnr = u_psnr = v_psnr = avg_psnr = 0.0
    for line in p.stderr.splitlines():
        if "PSNR " in line and "average:" in line:
            for tok in line.split():
                if tok.startswith("y:"):
                    y_psnr = float(tok[2:])
                elif tok.startswith("u:"):
                    u_psnr = float(tok[2:])
                elif tok.startswith("v:"):
                    v_psnr = float(tok[2:])
                elif tok.startswith("average:"):
                    avg_psnr = float(tok[8:])
    yuv_psnr = (6.0 * y_psnr + u_psnr + v_psnr) / 8.0 if (u_psnr > 0.0 or v_psnr > 0.0) else avg_psnr
    return y_psnr, yuv_psnr


def polyfit_cubic(x, y):
    n = 4
    A = [[x[i] ** (3 - j) for j in range(n)] for i in range(n)]
    b = list(y)
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(A[r][col]))
        A[col], A[piv] = A[piv], A[col]
        b[col], b[piv] = b[piv], b[col]
        for r in range(col + 1, n):
            factor = A[r][col] / A[col][col]
            for k in range(col, n):
                A[r][k] -= factor * A[col][k]
            b[r] -= factor * b[col]
    coeffs = [0.0] * n
    for r in range(n - 1, -1, -1):
        s = b[r] - sum(A[r][k] * coeffs[k] for k in range(r + 1, n))
        coeffs[r] = s / A[r][r]
    return coeffs


def poly_int(coeffs, x):
    return coeffs[0] * (x ** 4) / 4.0 + coeffs[1] * (x ** 3) / 3.0 + coeffs[2] * (x ** 2) / 2.0 + coeffs[3] * x


def bjontegaard_bdrate(r1, psnr1, r2, psnr2):
    if len(r1) < 4 or len(r2) < 4:
        return None
    p1 = sorted(zip(psnr1, [math.log10(r) for r in r1]))
    p2 = sorted(zip(psnr2, [math.log10(r) for r in r2]))
    x1, y1 = [t[0] for t in p1], [t[1] for t in p1]
    x2, y2 = [t[0] for t in p2], [t[1] for t in p2]
    c1 = polyfit_cubic(x1, y1)
    c2 = polyfit_cubic(x2, y2)
    lo = max(min(x1), min(x2))
    hi = min(max(x1), max(x2))
    if hi <= lo:
        return None
    avg_diff = ((poly_int(c2, hi) - poly_int(c2, lo)) - (poly_int(c1, hi) - poly_int(c1, lo))) / (hi - lo)
    return (10.0 ** avg_diff - 1.0) * 100.0


def parse_bench_stats(stdout: str):
    m = BENCH_STATS_RE.search(stdout)
    if not m:
        return None
    line = ""
    for ln in stdout.splitlines():
        if "BenchStats:" in ln:
            line = ln
            break
    kv = dict(re.findall(r"([A-Za-z0-9_/]+)=([0-9.]+)", line))
    res = {
        "ctus": int(m.group(1)),
        "tu_calls": int(m.group(2)),
        "tu_calls_per_ctu": float(m.group(3)),
        "max_tu_calls_per_ctu": int(m.group(4)) if m.group(4) is not None else None,
        "rdoq_calls": int(m.group(5)),
        "rdoq_calls_per_ctu": float(m.group(6)),
        "cabac_est_calls": int(m.group(7)),
        "cabac_est_calls_per_ctu": float(m.group(8)),
        "cabac_estbit_calls": int(m.group(9)),
        "cabac_estbit_calls_per_ctu": float(m.group(10)),
    }
    if "RMD_calls" in kv:
        ctus = max(1, res["ctus"])
        res["rmd_calls"] = int(kv["RMD_calls"])
        res["rmd_calls_per_ctu"] = float(kv["RMD_calls/CTU"])
        res["max_rmd_calls_per_ctu"] = int(kv["max_RMD_calls/CTU"])
        res["satd_samples"] = int(kv["SATD_samples"])
        res["satd_samples_per_ctu"] = float(kv["SATD_samples/CTU"])
        res["max_satd_samples_per_ctu"] = int(kv["max_SATD_samples/CTU"])
        res["tu_samples"] = int(kv["TU_samples"])
        res["tu_samples_per_ctu"] = float(kv["TU_samples/CTU"])
        res["max_tu_samples_per_ctu"] = int(kv["max_TU_samples/CTU"])
        res["tu_count_by_size"] = {
            "4x4": int(kv["TU_4x4"]),
            "8x8": int(kv["TU_8x8"]),
            "16x16": int(kv["TU_16x16"]),
            "32x32": int(kv["TU_32x32"]),
        }
        res["tu_count_by_size_per_ctu"] = {
            sz: round(cnt / ctus, 2) for sz, cnt in res["tu_count_by_size"].items()
        }
        res["max_tu_count_by_size_per_ctu"] = {
            "4x4": int(kv["max_TU_4x4/CTU"]),
            "8x8": int(kv["max_TU_8x8/CTU"]),
            "16x16": int(kv["max_TU_16x16/CTU"]),
            "32x32": int(kv["max_TU_32x32/CTU"]),
        }
    return res


def verify_hm_decode(hm_dec: str, bs_path: Path, rec_path: Path, dec_yuv: Path):
    p = subprocess.run([hm_dec, "-b", str(bs_path), "-o", str(dec_yuv)], capture_output=True, text=True)
    if p.returncode != 0:
        raise RuntimeError(f"TAppDecoder failed rc={p.returncode}: {(p.stderr or p.stdout).strip()}")
    if dec_yuv.read_bytes() != rec_path.read_bytes():
        raise RuntimeError(f"HM decode mismatch for {bs_path} vs {rec_path}")


def load_anchor_json(anchor_path: Path, dataset_set: str, entries: list, require_exact_qps=None):
    anchor = json.loads(anchor_path.read_text(encoding="utf-8"))
    anchor_set = anchor.get("dataset_set")
    if anchor_set and anchor_set != dataset_set:
        raise ValueError(f"Anchor dataset_set mismatch: expected '{dataset_set}', got '{anchor_set}' in {anchor_path}")
    anchor_clips = anchor.get("clips")
    if not isinstance(anchor_clips, dict):
        raise ValueError(f"Missing 'clips' map in anchor JSON: {anchor_path}")
    for clip in entries:
        cname = clip["name"]
        if cname not in anchor_clips:
            raise ValueError(f"Clip '{cname}' not found in anchor JSON: {anchor_path}")
        aclip = anchor_clips[cname]
        for field in ("width", "height", "fps", "frames"):
            if aclip.get(field) != clip.get(field):
                raise ValueError(
                    f"Clip '{cname}' {field} mismatch vs anchor JSON: expected {clip.get(field)}, got {aclip.get(field)}"
                )
        if require_exact_qps:
            reused_exact = find_reusable_runs(aclip, "edabk-exact (1T)", require_exact_qps)
            if reused_exact is None:
                raw_runs = aclip.get("configs", {}).get("edabk-exact (1T)")
                if not isinstance(raw_runs, list):
                    raise ValueError(
                        f"Missing 'edabk-exact (1T)' anchor runs for clip '{cname}' in {anchor_path} "
                        f"(required QPs {require_exact_qps})"
                    )
                avail_qps = [r.get("qp") for r in raw_runs if isinstance(r, dict) and "qp" in r]
                raise ValueError(
                    f"Incomplete or mismatched QPs for 'edabk-exact (1T)' on clip '{cname}' in {anchor_path}: "
                    f"expected {require_exact_qps}, got {avail_qps}"
                )
            for r in reused_exact:
                for metric in ("bitrate_kbps", "y_psnr_db", "yuv_psnr_db"):
                    val = r.get(metric)
                    if not isinstance(val, (int, float)) or isinstance(val, bool):
                        raise ValueError(
                            f"Invalid metric '{metric}' for 'edabk-exact (1T)' QP={r.get('qp')} "
                            f"on clip '{cname}' in {anchor_path}"
                        )
    return anchor


def resolve_anchor_label(configs: dict, modes: list, config_suffix: str, anchor_provided: bool) -> str:
    if "edabk-exact (1T)" in configs:
        return "edabk-exact (1T)"
    exact_suffixed = f"edabk-exact{config_suffix} (1T)"
    if exact_suffixed in configs:
        return exact_suffixed
    if anchor_provided:
        raise ValueError(
            "Missing 'edabk-exact (1T)' anchor runs; refusing to silently fall back to non-exact BD-rate anchor"
        )
    return f"edabk-{modes[0]}{config_suffix} (1T)"


X265_INFO_ENABLED = False


def build_x265_params(qp: int, single_thread: bool) -> str:
    xparams = f"aq-mode=0:ipratio=1.0:keyint=1:min-keyint=1:qp={qp}:info=0:log-level=error"
    if single_thread:
        xparams += ":pools=none:frame-threads=1:wpp=0"
    return xparams


def find_reusable_runs(anchor_clip: dict, label: str, required_qps: list, expected_x265_info=None):
    configs = anchor_clip.get("configs", {})
    runs = configs.get(label)
    if not isinstance(runs, list):
        return None
    by_qp = {r.get("qp"): dict(r) for r in runs if isinstance(r, dict) and "qp" in r}
    if any(qp not in by_qp for qp in required_qps):
        return None
    if expected_x265_info is not None:
        for qp in required_qps:
            r = by_qp[qp]
            if "x265_info" not in r or type(r["x265_info"]) is not bool or r["x265_info"] is not expected_x265_info:
                return None
    return [by_qp[qp] for qp in required_qps]


def main() -> int:
    parser = argparse.ArgumentParser(description="Standardized CPU/RAM/BD-rate/HW-load benchmark for edabk-hevc.")
    parser.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    parser.add_argument("--set", dest="dataset_set", choices=["quick_9f", "full_90f", "screen_content_9f"], default="quick_9f")
    parser.add_argument("--encoder", default=str(DEFAULT_ENCODER))
    parser.add_argument("--stats-encoder", default="", help="Optional EDABK_ENABLE_BENCH_COUNTERS=ON binary")
    parser.add_argument("--stats-qps", default="", help="Optional comma-separated QPs to run --stats-encoder on (default: all --qps)")
    parser.add_argument("--hm-decoder", default=find_default_hm_decoder())
    parser.add_argument("--no-verify-decode", action="store_true", help="Skip TAppDecoder byte-exact check for edabk")
    parser.add_argument("--cfg", default=str(DEFAULT_CFG))
    parser.add_argument("--qps", default="22,27,32,37")
    parser.add_argument("--modes", default="exact", help="Comma-separated edabk modes (exact,fast)")
    parser.add_argument("--presets", default="ultrafast,medium,slow")
    parser.add_argument("--clips", default="", help="Optional comma-separated clip name filter")
    parser.add_argument("--no-x265", action="store_true")
    parser.add_argument(
        "--anchor-json",
        default="",
        help="Optional anchor benchmark JSON (e.g. docs/reports/data/gen1-full90f-results.json) to reuse exact/x265 results",
    )
    parser.add_argument("--extra-args", default="", help="Extra CLI arguments appended to EncApp invocations")
    parser.add_argument("--config-suffix", default="", help="Optional suffix appended to edabk config labels")
    parser.add_argument("--json-out", default="")
    parser.add_argument("--md-out", default="")
    args = parser.parse_args()

    enc = Path(args.encoder).resolve()
    cfg = Path(args.cfg).resolve()
    manifest_path = Path(args.manifest).resolve()
    stats_enc = Path(args.stats_encoder).resolve() if args.stats_encoder else None
    anchor_path = Path(args.anchor_json).resolve() if args.anchor_json else None
    hm_dec = "" if args.no_verify_decode else args.hm_decoder
    for label, p in (("encoder", enc), ("cfg", cfg), ("manifest", manifest_path)):
        if not p.is_file():
            print(f"ERROR: Missing {label}: {p}", file=sys.stderr)
            return 2
    if hm_dec and not os.path.isfile(hm_dec):
        print(f"ERROR: Missing hm-decoder: {hm_dec}", file=sys.stderr)
        return 2
    if stats_enc and not stats_enc.is_file():
        print(f"ERROR: Missing stats-encoder: {stats_enc}", file=sys.stderr)
        return 2
    if anchor_path and not anchor_path.is_file():
        print(f"ERROR: Missing anchor-json: {anchor_path}", file=sys.stderr)
        return 2

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    entries = manifest[args.dataset_set]
    if args.clips:
        wanted = {c.strip() for c in args.clips.split(",") if c.strip()}
        entries = [e for e in entries if e["name"] in wanted]
    if not entries:
        print("ERROR: No clips selected.", file=sys.stderr)
        return 2

    qps = [int(q.strip()) for q in args.qps.split(",") if q.strip()]
    stats_qps = {int(q.strip()) for q in args.stats_qps.split(",") if q.strip()} if args.stats_qps else set()
    modes = [m.strip().lower() for m in args.modes.split(",") if m.strip()]
    presets = [p.strip() for p in args.presets.split(",") if p.strip()]
    extra_enc_args = shlex.split(args.extra_args) if args.extra_args else []
    for m in modes:
        if m not in ("exact", "fast"):
            print(f"ERROR: Invalid mode '{m}' (expected exact or fast)", file=sys.stderr)
            return 2

    anchor_data = None
    if anchor_path:
        try:
            anchor_data = load_anchor_json(
                anchor_path,
                args.dataset_set,
                entries,
                require_exact_qps=(qps if "exact" not in modes else None),
            )
        except (ValueError, json.JSONDecodeError) as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2

    with tempfile.TemporaryDirectory(prefix="edabk_bench_") as tmp_str:
        work = Path(tmp_str)

        # Warm-up 1 frame on first clip at QP 32
        first = entries[0]
        wdir = work / "warmup"
        wdir.mkdir()
        run_timed([enc, "-c", cfg, "-i", first["file"], "-wdt", first["width"], "-hgt", first["height"],
                   "-fr", first["fps"], "-f", 1, "-q", 32, f"--mode={modes[0]}"] + extra_enc_args + ["-b", wdir / "w.bin"], wdir)

        git_commit = get_git_commit()
        compiler_ver = get_compiler_version()

        report = {
            "dataset_set": args.dataset_set,
            "git_commit": git_commit,
            "compiler": compiler_ver,
            "modes": modes,
            "qps": qps,
            "encoder": str(enc),
            "stats_encoder": str(stats_enc) if stats_enc else None,
            "anchor_json": str(anchor_path) if anchor_path else None,
            "x265_info": X265_INFO_ENABLED,
            "clips": {},
            "summary": {},
        }

        md_lines = [
            f"# Benchmark (`{args.dataset_set}`, `{enc.name}`)",
            "",
            f"Commit: `{git_commit}`, Compiler: `{compiler_ver}`",
            "",
            "| Clip | Config | QP32 FPS | QP32 Peak MiB | QP32 kbps | QP32 Y-PSNR (dB) | BD-rate Y vs exact | BD-rate YUV vs exact | avg TU/CTU | max TU/CTU | RDOQ/CTU | RMD/CTU | SATD_pels/CTU | max_SATD_pels/CTU | TU_pels/CTU | CABAC_est/CTU | CABAC_estBit/CTU |",
            "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
        ]

        bd_accum = {}
        for clip in entries:
            cname = clip["name"]
            yuv = Path(clip["file"])
            w, h, fps, frames = clip["width"], clip["height"], clip["fps"], clip["frames"]
            clip_res = {"width": w, "height": h, "fps": fps, "frames": frames, "configs": {}, "bdrate_vs_edabk": {}}
            anchor_clip = anchor_data["clips"][cname] if anchor_data else None
            reused_configs = []

            if anchor_clip and "exact" not in modes:
                reused_exact = find_reusable_runs(anchor_clip, "edabk-exact (1T)", qps)
                if reused_exact is not None:
                    clip_res["configs"]["edabk-exact (1T)"] = reused_exact
                    reused_configs.append("edabk-exact (1T)")
                    print(f"[{cname} {w}x{h}] {'edabk-exact (1T)':18s}: reused from anchor JSON ({len(reused_exact)} QPs)", flush=True)

            cfgs_to_run = [(f"edabk-{m}{args.config_suffix} (1T)", "edabk", m, True) for m in modes]
            if not args.no_x265:
                x265_candidates = [(f"x265-{p} (1T)", "x265", p, True) for p in presets]
                x265_candidates.append(("x265-medium (MT)", "x265", "medium", False))
                for label, kind, preset, single_thread in x265_candidates:
                    req_qps = qps if single_thread else ([32] if 32 in qps else [qps[len(qps) // 2]])
                    reused_x265 = (
                        find_reusable_runs(anchor_clip, label, req_qps, expected_x265_info=X265_INFO_ENABLED)
                        if anchor_clip
                        else None
                    )
                    if reused_x265 is not None:
                        clip_res["configs"][label] = reused_x265
                        reused_configs.append(label)
                        print(f"[{cname} {w}x{h}] {label:18s}: reused from anchor JSON ({len(reused_x265)} QPs)", flush=True)
                    else:
                        cfgs_to_run.append((label, kind, preset, single_thread))

            if reused_configs:
                clip_res["reused_configs"] = reused_configs

            for label, kind, preset, single_thread in cfgs_to_run:
                run_qps = qps if single_thread else ([32] if 32 in qps else [qps[len(qps) // 2]])
                runs = []
                for qp in run_qps:
                    tag = f"{cname}_{label.replace(' ', '_').replace('(', '').replace(')', '')}_qp{qp}"
                    rdir = work / tag
                    rdir.mkdir(parents=True, exist_ok=True)
                    bs = rdir / "out.hevc"
                    rec = rdir / "rec.yuv"
                    hw_stats = None

                    if kind == "edabk":
                        cmd = [enc, "-c", cfg, "-i", yuv, "-wdt", w, "-hgt", h, "-fr", fps, "-f", frames, "-q", qp,
                               f"--mode={preset}"] + extra_enc_args + ["-b", bs, "-o", rec]
                        elapsed, peak_mib, _ = run_timed(cmd, rdir)
                        if hm_dec:
                            verify_hm_decode(hm_dec, bs, rec, rdir / "hm_dec.yuv")
                        if stats_enc is not None and (not stats_qps or qp in stats_qps):
                            sdir = rdir / "stats_run"
                            sdir.mkdir()
                            scmd = [stats_enc, "-c", cfg, "-i", yuv, "-wdt", w, "-hgt", h, "-fr", fps, "-f", frames, "-q", qp,
                                    f"--mode={preset}"] + extra_enc_args + ["-b", sdir / "s.hevc"]
                            _, _, sout = run_timed(scmd, sdir)
                            stats_bs = sdir / "s.hevc"
                            if stats_bs.read_bytes() != bs.read_bytes():
                                raise RuntimeError(
                                    f"Stats-encoder bitstream mismatch for {cname} {label} QP={qp}"
                                )
                            hw_stats = parse_bench_stats(sout)
                            if hw_stats is None:
                                raise RuntimeError(
                                    f"Missing BenchStats output from --stats-encoder for {cname} {label} QP={qp}"
                                )
                    else:
                        xparams = build_x265_params(qp, single_thread)
                        cmd = [
                            "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
                            "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", str(fps), "-i", yuv,
                            "-c:v", "libx265", "-preset", preset, "-tune", "psnr", "-x265-params", xparams,
                            "-f", "hevc", bs,
                        ]
                        elapsed, peak_mib, _ = run_timed(cmd, rdir)
                        decode_hevc(bs, rec)

                    bs_bytes = bs.stat().st_size
                    bitrate_kbps = (bs_bytes * 8.0) / (frames / float(fps)) / 1000.0
                    enc_fps = frames / max(elapsed, 1e-6)
                    y_psnr, yuv_psnr = compute_psnr(yuv, rec, w, h)
                    row = {
                        "qp": qp,
                        "elapsed_s": round(elapsed, 3),
                        "fps": round(enc_fps, 2),
                        "peak_mib": round(peak_mib, 1),
                        "bytes": bs_bytes,
                        "bitrate_kbps": round(bitrate_kbps, 2),
                        "y_psnr_db": round(y_psnr, 3),
                        "yuv_psnr_db": round(yuv_psnr, 3),
                    }
                    if hw_stats:
                        row["hw_stats"] = hw_stats
                    if kind == "x265":
                        row["x265_info"] = X265_INFO_ENABLED
                    runs.append(row)
                    hw_str = ""
                    if hw_stats:
                        max_tu = hw_stats["max_tu_calls_per_ctu"]
                        max_tu_str = f" maxTU/CTU={max_tu}" if max_tu is not None else ""
                        rmd_str = (
                            f" RMD/CTU={hw_stats['rmd_calls_per_ctu']:.1f}"
                            f" SATD_pels/CTU={hw_stats['satd_samples_per_ctu']:.0f}"
                            f" TU_pels/CTU={hw_stats['tu_samples_per_ctu']:.0f}"
                            if "rmd_calls_per_ctu" in hw_stats else ""
                        )
                        hw_str = (
                            f" | TU/CTU={hw_stats['tu_calls_per_ctu']:.1f}"
                            f"{max_tu_str}"
                            f" RDOQ/CTU={hw_stats['rdoq_calls_per_ctu']:.1f}"
                            f"{rmd_str}"
                            f" CABAC_est/CTU={hw_stats['cabac_est_calls_per_ctu']:.1f}"
                            f" CABAC_estBit/CTU={hw_stats['cabac_estbit_calls_per_ctu']:.1f}"
                        )
                    print(f"[{cname} {w}x{h}] {label:18s} QP={qp}: {elapsed:6.3f}s ({enc_fps:6.2f} fps) | {peak_mib:5.1f} MiB | {bitrate_kbps:9.1f} kbps | Y={y_psnr:.3f}dB{hw_str}", flush=True)
                    shutil.rmtree(rdir, ignore_errors=True)
                clip_res["configs"][label] = runs

            anchor_label = resolve_anchor_label(clip_res["configs"], modes, args.config_suffix, anchor_data is not None)
            clip_res["anchor_label"] = anchor_label
            anchor = clip_res["configs"][anchor_label]
            a_rates = [r["bitrate_kbps"] for r in anchor]
            a_y = [r["y_psnr_db"] for r in anchor]
            a_yuv = [r["yuv_psnr_db"] for r in anchor]

            for label, runs in clip_res["configs"].items():
                if label == anchor_label:
                    bd_y, bd_yuv = 0.0, 0.0
                elif len(runs) == 4 and len(anchor) == 4:
                    bd_y = bjontegaard_bdrate(a_rates, a_y, [r["bitrate_kbps"] for r in runs], [r["y_psnr_db"] for r in runs])
                    bd_yuv = bjontegaard_bdrate(a_rates, a_yuv, [r["bitrate_kbps"] for r in runs], [r["yuv_psnr_db"] for r in runs])
                    clip_res["bdrate_vs_edabk"][label] = {
                        "bd_rate_y_pct": round(bd_y, 2) if bd_y is not None else None,
                        "bd_rate_yuv_pct": round(bd_yuv, 2) if bd_yuv is not None else None,
                    }
                    if bd_y is not None and bd_yuv is not None:
                        bd_accum.setdefault(label, []).append((bd_y, bd_yuv))
                else:
                    bd_y = bd_yuv = None

                r32 = next((r for r in runs if r["qp"] == 32), runs[0])
                hw = r32.get("hw_stats")
                bd_y_str = f"{bd_y:+.2f}%" if bd_y is not None else "—"
                bd_yuv_str = f"{bd_yuv:+.2f}%" if bd_yuv is not None else "—"
                tu_s = f"{hw['tu_calls_per_ctu']:.1f}" if hw else "—"
                max_tu_s = f"{hw['max_tu_calls_per_ctu']}" if (hw and hw.get("max_tu_calls_per_ctu") is not None) else "—"
                rq_s = f"{hw['rdoq_calls_per_ctu']:.1f}" if hw else "—"
                rmd_s = f"{hw['rmd_calls_per_ctu']:.1f}" if (hw and "rmd_calls_per_ctu" in hw) else "—"
                satd_s = f"{hw['satd_samples_per_ctu']:.0f}" if (hw and "satd_samples_per_ctu" in hw) else "—"
                max_satd_s = f"{hw['max_satd_samples_per_ctu']}" if (hw and "max_satd_samples_per_ctu" in hw) else "—"
                tup_s = f"{hw['tu_samples_per_ctu']:.0f}" if (hw and "tu_samples_per_ctu" in hw) else "—"
                cb_s = f"{hw['cabac_est_calls_per_ctu']:.1f}" if hw else "—"
                ceb_s = f"{hw['cabac_estbit_calls_per_ctu']:.1f}" if hw else "—"
                md_lines.append(
                    f"| `{cname}` | `{label}` | {r32['fps']:.2f} | {r32['peak_mib']:.1f} | {r32['bitrate_kbps']:.1f} | {r32['y_psnr_db']:.3f} | {bd_y_str} | {bd_yuv_str} | {tu_s} | {max_tu_s} | {rq_s} | {rmd_s} | {satd_s} | {max_satd_s} | {tup_s} | {cb_s} | {ceb_s} |"
                )

            report["clips"][cname] = clip_res

        avg_bd = {}
        print("\n=== AVERAGE BD-RATE vs edabk-hevc (0.00%) ===")
        for label, vals in bd_accum.items():
            my = sum(v[0] for v in vals) / len(vals)
            myuv = sum(v[1] for v in vals) / len(vals)
            avg_bd[label] = {"avg_bd_rate_y_pct": round(my, 2), "avg_bd_rate_yuv_pct": round(myuv, 2)}
            print(f"  {label:20s}: Y={my:+.2f}%, YUV={myuv:+.2f}%")
        report["summary"]["avg_bdrate_vs_edabk"] = avg_bd

        if args.json_out:
            Path(args.json_out).write_text(json.dumps(report, indent=2), encoding="utf-8")
        if args.md_out:
            Path(args.md_out).write_text("\n".join(md_lines) + "\n", encoding="utf-8")

    return 0


if __name__ == "__main__":
    sys.exit(main())
