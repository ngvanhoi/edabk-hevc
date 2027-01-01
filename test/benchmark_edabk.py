#!/usr/bin/env python3
"""
Standardized All-Intra Benchmark for edabk-hevc.

Measures on real YUV sequences from datasets/manifest.json:
  - Wall-clock encode time (s), FPS, Peak RSS (MiB)
  - Bitrate (kbps @ clip fps), Y-PSNR (dB), YUV-PSNR (dB)
  - Bjøntegaard BD-rate Y & YUV (%) relative to edabk-hevc exact baseline over QP 22, 27, 32, 37
  - Fair comparison against standalone x265 CLI (--tune psnr --aq-mode 0 --ipratio 1.0 --keyint 1 --repeat-headers --no-info --recon)
  - Symmetric rec.yuv output + TAppDecoderStatic byte-exact verification for both edabk and x265
  - Optional FPGA hardware-load counters (TU_calls/CTU, RDOQ_calls/CTU, CABAC_est_calls/CTU)
    collected from a separate EDABK_ENABLE_BENCH_COUNTERS=ON binary so Release timing is clean.

Fast A/B: run --modes fast with the baseline build and --json-out baseline.json, then use
a different binary with the same profile and --fast-anchor-json baseline.json --csv-out points.csv.
RMD settings are optional metadata from the CMake build directory (bin/EncApp).
"""

import argparse
import copy
import csv
import hashlib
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


from hm_utils import find_default_hm_decoder


def get_git_commit() -> str:
    try:
        p = subprocess.run(["git", "-C", str(EDABK_ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True, timeout=5)
        if p.returncode == 0 and p.stdout.strip():
            return p.stdout.strip()
    except Exception:
        pass
    return "unknown"


def get_compiler_version(encoder: Path = DEFAULT_ENCODER) -> str:
    cxx = os.environ.get("CXX", "")
    if not cxx:
        cache_path = encoder.parent.parent / "CMakeCache.txt"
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


def compute_psnr(orig_yuv: Path, rec_yuv: Path, w: int, h: int):
    cmd = [
        "ffmpeg", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(rec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(orig_yuv),
        "-lavfi", "psnr=shortest=1", "-f", "null", "-",
    ]
    p = subprocess.run(cmd, capture_output=True, text=True, check=True)
    y_psnr = u_psnr = v_psnr = avg_psnr = None
    found_summary = False
    for line in p.stderr.splitlines():
        if "PSNR " in line and "average:" in line:
            found_summary = True
            for tok in line.split():
                if tok.startswith("y:"):
                    y_psnr = float(tok[2:])
                elif tok.startswith("u:"):
                    u_psnr = float(tok[2:])
                elif tok.startswith("v:"):
                    v_psnr = float(tok[2:])
                elif tok.startswith("average:"):
                    avg_psnr = float(tok[8:])
    if not found_summary or y_psnr is None or avg_psnr is None:
        raise RuntimeError(f"Failed to parse PSNR summary from ffmpeg stderr:\n{p.stderr}")
    if not math.isfinite(y_psnr) or not math.isfinite(avg_psnr):
        raise RuntimeError(f"Non-finite PSNR parsed from ffmpeg stderr:\n{p.stderr}")
    has_uv = (
        u_psnr is not None and v_psnr is not None
        and math.isfinite(u_psnr) and math.isfinite(v_psnr)
        and (u_psnr > 0.0 or v_psnr > 0.0)
    )
    yuv_psnr = (6.0 * y_psnr + u_psnr + v_psnr) / 8.0 if has_uv else avg_psnr
    if not math.isfinite(yuv_psnr):
        raise RuntimeError(f"Non-finite YUV PSNR computed from ffmpeg stderr:\n{p.stderr}")
    return y_psnr, yuv_psnr


def compute_ssim(orig_yuv: Path, rec_yuv: Path, w: int, h: int) -> float | None:
    cmd = [
        "ffmpeg", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(rec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", str(orig_yuv),
        "-lavfi", "ssim=shortest=1", "-f", "null", "-",
    ]
    p = subprocess.run(cmd, capture_output=True, text=True, check=True)
    for line in p.stderr.splitlines():
        if "SSIM " in line and "All:" in line:
            m = re.search(r"All:([0-9.]+)", line)
            if m:
                val = float(m.group(1))
                if math.isfinite(val) and 0.0 < val <= 1.0:
                    return val
    return None


def ssim_to_db(ssim_val) -> float | None:
    if not isinstance(ssim_val, (int, float)) or isinstance(ssim_val, bool):
        return None
    if not math.isfinite(ssim_val) or not (0.0 < ssim_val < 1.0):
        return None
    return -10.0 * math.log10(1.0 - ssim_val)


def _pchip_slopes(x: list[float], y: list[float]) -> list[float]:
    """Compute shape-preserving Fritsch-Carlson / Moler PCHIP derivatives."""
    n = len(x)
    h = [x[i + 1] - x[i] for i in range(n - 1)]
    delta = [(y[i + 1] - y[i]) / h[i] for i in range(n - 1)]
    d = [0.0] * n

    for k in range(1, n - 1):
        if delta[k - 1] == 0.0 or delta[k] == 0.0 or (delta[k - 1] > 0.0) != (delta[k] > 0.0):
            d[k] = 0.0
        else:
            w1 = 2.0 * h[k] + h[k - 1]
            w2 = h[k] + 2.0 * h[k - 1]
            d[k] = (w1 + w2) / (w1 / delta[k - 1] + w2 / delta[k])

    d0 = ((2.0 * h[0] + h[1]) * delta[0] - h[0] * delta[1]) / (h[0] + h[1])
    if d0 * delta[0] <= 0.0:
        d0 = 0.0
    elif (delta[0] > 0.0) != (delta[1] > 0.0) and abs(d0) > abs(3.0 * delta[0]):
        d0 = 3.0 * delta[0]
    d[0] = d0

    dn = ((2.0 * h[-1] + h[-2]) * delta[-1] - h[-1] * delta[-2]) / (h[-1] + h[-2])
    if dn * delta[-1] <= 0.0:
        dn = 0.0
    elif (delta[-1] > 0.0) != (delta[-2] > 0.0) and abs(dn) > abs(3.0 * delta[-1]):
        dn = 3.0 * delta[-1]
    d[-1] = dn
    return d


def _pchip_integrate(x: list[float], y: list[float], d: list[float], lo: float, hi: float) -> float:
    """Integrate a cubic Hermite PCHIP spline exactly over [lo, hi]."""
    total = 0.0
    for k in range(len(x) - 1):
        seg_a = max(lo, x[k])
        seg_b = min(hi, x[k + 1])
        if seg_b <= seg_a:
            continue
        hk = x[k + 1] - x[k]
        delta_k = (y[k + 1] - y[k]) / hk
        c = (3.0 * delta_k - 2.0 * d[k] - d[k + 1]) / hk
        q = (d[k] + d[k + 1] - 2.0 * delta_k) / (hk * hk)
        sa = seg_a - x[k]
        sb = seg_b - x[k]
        fa = y[k] * sa + 0.5 * d[k] * sa * sa + (c / 3.0) * sa * sa * sa + 0.25 * q * sa * sa * sa * sa
        fb = y[k] * sb + 0.5 * d[k] * sb * sb + (c / 3.0) * sb * sb * sb + 0.25 * q * sb * sb * sb * sb
        total += fb - fa
    return total


def bjontegaard_bdrate(r1, psnr1, r2, psnr2):
    """Compute Bjøntegaard BD-rate (%) using monotonicity-preserving PCHIP (JCT-VC/JVET standard)."""
    if len(r1) != len(psnr1) or len(r2) != len(psnr2):
        return None
    if len(r1) < 4 or len(r2) < 4:
        return None
    if not all(isinstance(r, (int, float)) and not isinstance(r, bool) and math.isfinite(r) and r > 0.0 for r in list(r1) + list(r2)):
        return None
    if not all(isinstance(p, (int, float)) and not isinstance(p, bool) and math.isfinite(p) for p in list(psnr1) + list(psnr2)):
        return None
    p1 = sorted(zip(psnr1, [math.log10(r) for r in r1]))
    p2 = sorted(zip(psnr2, [math.log10(r) for r in r2]))
    x1, y1 = [t[0] for t in p1], [t[1] for t in p1]
    x2, y2 = [t[0] for t in p2], [t[1] for t in p2]
    if len(set(x1)) != len(x1) or len(set(x2)) != len(x2):
        return None
    lo = max(x1[0], x2[0])
    hi = min(x1[-1], x2[-1])
    if hi <= lo:
        return None
    d1 = _pchip_slopes(x1, y1)
    d2 = _pchip_slopes(x2, y2)
    avg_diff = (_pchip_integrate(x2, y2, d2, lo, hi) - _pchip_integrate(x1, y1, d1, lo, hi)) / (hi - lo)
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
    if "RMD_cands/PU" in kv:
        res["rmd_candidates_per_pu"] = float(kv["RMD_cands/PU"])
    if "max_RMD_cands/PU" in kv:
        res["max_rmd_candidates_per_pu"] = int(kv["max_RMD_cands/PU"])
    if "Stage1_SATD/CTU" in kv:
        res["stage1_satd_per_ctu"] = float(kv["Stage1_SATD/CTU"])
        res["max_stage1_satd_per_ctu"] = int(kv["max_Stage1_SATD/CTU"])
        res["late_satd_per_ctu"] = float(kv["Late_SATD/CTU"])
        res["max_late_satd_per_ctu"] = int(kv["max_Late_SATD/CTU"])
        res["pre_pus_per_ctu"] = float(kv["Pre_PUs/CTU"])
        res["used_pus_per_ctu"] = float(kv["Used_PUs/CTU"])
        res["wasted_satd_per_ctu"] = float(kv["Wasted_SATD/CTU"])
        res["mpm0_miss_pct"] = float(kv["MPM0_miss_pct"])
    if "CABAC_bins/CTU" in kv:
        res["cabac_ctx_bins_per_ctu"] = float(kv["CABAC_ctx_bins/CTU"])
        res["max_cabac_ctx_bins_per_ctu"] = int(kv["max_CABAC_ctx_bins/CTU"])
        res["cabac_ep_bins_per_ctu"] = float(kv["CABAC_ep_bins/CTU"])
        res["max_cabac_ep_bins_per_ctu"] = int(kv["max_CABAC_ep_bins/CTU"])
        res["cabac_trm_bins_per_ctu"] = float(kv["CABAC_trm_bins/CTU"])
        res["cabac_bins_per_ctu"] = float(kv["CABAC_bins/CTU"])
        res["max_cabac_bins_per_ctu"] = int(kv["max_CABAC_bins/CTU"])
        res["cabac_bytes_per_ctu"] = float(kv["CABAC_bytes/CTU"])
        res["max_cabac_bytes_per_ctu"] = int(kv["max_CABAC_bytes/CTU"])
    if "Tiles" in kv:
        res["tiles"] = int(kv["Tiles"])
        res["tile_tu_imbalance"] = float(kv["Tile_TU_imbalance"])
        res["tile_satd_imbalance"] = float(kv["Tile_SATD_imbalance"])
        res["tile_bins_imbalance"] = float(kv["Tile_bins_imbalance"])
    return res


def validate_extra_enc_args(extra_args: list[str]) -> list[str]:
    """Keep the measured input, configuration, mode and QP under benchmark control."""
    for tok in extra_args:
        flag = tok.split("=", 1)[0].strip().lower()
        if flag in ("-c", "-i", "-wdt", "-hgt", "-fr", "-fs", "-f", "--inputfile", "--sourcewidth",
                    "--sourceheight", "--framerate", "--frameskip", "--framestobeencoded"):
            raise ValueError(f"--extra-args cannot override benchmark-managed input or config flag '{tok}'")
        if flag in ("-q", "--qp", "-qp") or (len(tok) > 2 and tok[:2].lower() == "-q" and tok[2:].isdigit()):
            raise ValueError(
                f"--extra-args cannot override benchmark-managed QP flag '{tok}' (use --qps instead)"
            )
        if flag in ("-m", "--mode", "-mode"):
            raise ValueError(
                f"--extra-args cannot override benchmark-managed mode flag '{tok}' (use --modes instead)"
            )
    return extra_args


def compute_bdrate_vs_anchor(configs: dict, anchor_label: str, *, round_digits: int | None = 2) -> dict:
    """Compute BD-rate Y/YUV independently against anchor_label for every 4-QP config."""
    out = {}
    anchor = configs.get(anchor_label)
    if not isinstance(anchor, list) or len(anchor) != 4 or not all(isinstance(r, dict) for r in anchor):
        return out
    a_rates = [r.get("bitrate_kbps") for r in anchor]
    a_y = [r.get("y_psnr_db") for r in anchor]
    a_yuv = [r.get("yuv_psnr_db") for r in anchor]
    a_ssim_db = [ssim_to_db(r.get("ssim")) for r in anchor]
    for label, runs in configs.items():
        if label == anchor_label or not isinstance(runs, list) or len(runs) != 4 or not all(isinstance(r, dict) for r in runs):
            continue
        t_rates = [r.get("bitrate_kbps") for r in runs]
        bd_y = bjontegaard_bdrate(a_rates, a_y, t_rates, [r.get("y_psnr_db") for r in runs])
        bd_yuv = bjontegaard_bdrate(a_rates, a_yuv, t_rates, [r.get("yuv_psnr_db") for r in runs])
        t_ssim_db = [ssim_to_db(r.get("ssim")) for r in runs]
        bd_ssim = (
            bjontegaard_bdrate(a_rates, a_ssim_db, t_rates, t_ssim_db)
            if (all(v is not None for v in a_ssim_db) and all(v is not None for v in t_ssim_db))
            else None
        )
        if round_digits is None:
            entry = {
                "bd_rate_y_pct": bd_y,
                "bd_rate_yuv_pct": bd_yuv,
            }
            if bd_ssim is not None:
                entry["bd_rate_ssim_pct"] = bd_ssim
            out[label] = entry
        else:
            entry = {
                "bd_rate_y_pct": round(bd_y, round_digits) if bd_y is not None else None,
                "bd_rate_yuv_pct": round(bd_yuv, round_digits) if bd_yuv is not None else None,
            }
            if bd_ssim is not None:
                entry["bd_rate_ssim_pct"] = round(bd_ssim, round_digits)
            out[label] = entry
    return out


def accumulate_bdrate(accum: dict, label: str, bd_y, bd_yuv, bd_ssim=None) -> None:
    """Accumulate BD-Y, BD-YUV, and optional BD-SSIM independently so one degenerate metric does not drop the others."""
    if bd_y is not None:
        accum.setdefault(label, {"y": [], "yuv": [], "ssim": []})["y"].append(bd_y)
    if bd_yuv is not None:
        accum.setdefault(label, {"y": [], "yuv": [], "ssim": []})["yuv"].append(bd_yuv)
    if bd_ssim is not None:
        accum.setdefault(label, {"y": [], "yuv": [], "ssim": []})["ssim"].append(bd_ssim)


def summarize_bdrate_accum(accum: dict) -> dict:
    """Average unrounded BD-Y/BD-YUV (and optional BD-SSIM) buckets independently and report valid clip counts."""
    out = {}
    for label, buckets in accum.items():
        ys = buckets.get("y", [])
        yuvs = buckets.get("yuv", [])
        ssims = buckets.get("ssim", [])
        if not ys and not yuvs and not ssims:
            continue
        my = (sum(ys) / len(ys)) if ys else None
        myuv = (sum(yuvs) / len(yuvs)) if yuvs else None
        entry = {
            "avg_bd_rate_y_pct": round(my, 2) if my is not None else None,
            "avg_bd_rate_yuv_pct": round(myuv, 2) if myuv is not None else None,
            "valid_clips_y": len(ys),
            "valid_clips_yuv": len(yuvs),
        }
        if ssims:
            entry["avg_bd_rate_ssim_pct"] = round(sum(ssims) / len(ssims), 2)
            entry["valid_clips_ssim"] = len(ssims)
        out[label] = entry
    return out


def round_bdrate_map(raw_map: dict, digits: int = 2) -> dict:
    """Round each BD-rate Y/YUV (and optional SSIM) entry to digits while preserving None."""
    out = {}
    for lbl, bd_pair in raw_map.items():
        entry = {
            "bd_rate_y_pct": round(bd_pair["bd_rate_y_pct"], digits) if bd_pair["bd_rate_y_pct"] is not None else None,
            "bd_rate_yuv_pct": round(bd_pair["bd_rate_yuv_pct"], digits) if bd_pair["bd_rate_yuv_pct"] is not None else None,
        }
        if "bd_rate_ssim_pct" in bd_pair:
            entry["bd_rate_ssim_pct"] = round(bd_pair["bd_rate_ssim_pct"], digits) if bd_pair["bd_rate_ssim_pct"] is not None else None
        out[lbl] = entry
    return out


def merge_clip_profile_result(merged: dict | None, pdata: dict, cname: str, tile_configs: list[str], prof: str) -> dict:
    """Merge one tile profile JSON payload for a clip and refresh bdrate_vs_x265_medium across all profiles."""
    pclip = copy.deepcopy(pdata["clips"][cname])
    if merged is None:
        pclip["bdrate_vs_x265_medium"] = compute_bdrate_vs_anchor(pclip["configs"], "x265-medium (1T)")
        return {
            "dataset_set": pdata["dataset_set"],
            "git_commit": pdata["git_commit"],
            "compiler": pdata["compiler"],
            "modes": pdata["modes"],
            "qps": pdata["qps"],
            "tile_configs": list(tile_configs),
            "cfg_sha256": pdata.get("cfg_sha256"),
            "x265_info": pdata.get("x265_info"),
            "x265_runner": pdata.get("x265_runner"),
            "x265_recon": pdata.get("x265_recon"),
            "clips": {cname: pclip},
        }

    dst_clip = merged["clips"][cname]
    if pclip.get("anchor_label") != dst_clip.get("anchor_label"):
        raise ValueError(
            f"Inconsistent anchor_label for clip '{cname}' profile '{prof}': "
            f"expected '{dst_clip.get('anchor_label')}', got '{pclip.get('anchor_label')}'"
        )
    newly_added = set()
    for k, v in pclip["configs"].items():
        if k not in dst_clip["configs"]:
            dst_clip["configs"][k] = v
            newly_added.add(k)
    dst_clip.setdefault("bdrate_vs_edabk", {})
    for k, v in pclip.get("bdrate_vs_edabk", {}).items():
        dst_clip["bdrate_vs_edabk"][k] = v
    if "reused_configs" in pclip:
        existing = set(dst_clip.get("reused_configs", []))
        existing.update(k for k in pclip["reused_configs"] if k in newly_added)
        if existing:
            dst_clip["reused_configs"] = sorted(existing)
    dst_clip["bdrate_vs_x265_medium"] = compute_bdrate_vs_anchor(dst_clip["configs"], "x265-medium (1T)")
    return merged


def _fmt_bd_pct(val) -> str:
    return f"{val:+.2f}%" if val is not None else "—"


def aggregate_full90f_clips(clip_entries: list[tuple[str, dict, list[str]]], commit_sha: str) -> tuple[dict, list[str]]:
    """Aggregate per-clip full_90f results using unrounded per-clip BD-rates and independent Y/YUV buckets."""
    merged = {
        "dataset_set": "full_90f",
        "commit_sha": commit_sha,
        "modes": [],
        "tile_configs": [],
        "qps": [],
        "anchor_label": None,
        "cfg_sha256": None,
        "x265_info": None,
        "x265_runner": None,
        "x265_recon": None,
        "clips": {},
        "summary": {"avg_bdrate_vs_edabk": {}, "avg_bdrate_vs_x265_medium": {}},
        "runner_env": {},
    }
    anchor_labels = []
    bd_accum = {}
    bd_x265m_accum = {}
    md_rows = []

    for cname, data, env_lines in clip_entries:
        if not merged["modes"]:
            merged["modes"] = list(data["modes"])
            merged["tile_configs"] = list(data.get("tile_configs", []))
            merged["qps"] = list(data["qps"])
        if merged["cfg_sha256"] is None and "cfg_sha256" in data:
            merged["cfg_sha256"] = data["cfg_sha256"]
        if merged["x265_info"] is None and "x265_info" in data:
            merged["x265_info"] = data["x265_info"]
        if merged["x265_runner"] is None and "x265_runner" in data:
            merged["x265_runner"] = data["x265_runner"]
        if merged["x265_recon"] is None and "x265_recon" in data:
            merged["x265_recon"] = data["x265_recon"]

        clip_res = copy.deepcopy(data["clips"][cname])
        anchor_label = clip_res.get("anchor_label")
        if not anchor_label:
            raise ValueError(f"Missing anchor_label for clip '{cname}'")
        if anchor_label not in anchor_labels:
            anchor_labels.append(anchor_label)

        raw_edabk = compute_bdrate_vs_anchor(clip_res["configs"], anchor_label, round_digits=None)
        clip_res["bdrate_vs_edabk"] = round_bdrate_map(raw_edabk)
        for label, bd_pair in raw_edabk.items():
            accumulate_bdrate(bd_accum, label, bd_pair["bd_rate_y_pct"], bd_pair["bd_rate_yuv_pct"], bd_pair.get("bd_rate_ssim_pct"))

        raw_x265m = compute_bdrate_vs_anchor(clip_res["configs"], "x265-medium (1T)", round_digits=None)
        clip_res["bdrate_vs_x265_medium"] = round_bdrate_map(raw_x265m)
        for label, bd_pair in raw_x265m.items():
            accumulate_bdrate(bd_x265m_accum, label, bd_pair["bd_rate_y_pct"], bd_pair["bd_rate_yuv_pct"], bd_pair.get("bd_rate_ssim_pct"))

        merged["clips"][cname] = clip_res
        if env_lines:
            merged["runner_env"][cname] = list(env_lines)

        reused_set = set(clip_res.get("reused_configs", []))
        for label, runs in clip_res["configs"].items():
            sample = next((r for r in runs if r["qp"] == 32), runs[0])
            bd = clip_res["bdrate_vs_edabk"].get(label)
            is_reused = label in reused_set
            label_col = f"`{label}` (reused)" if is_reused else f"`{label}`"
            fps_s = "—" if is_reused else f"{sample['fps']:.2f}"
            ram_s = "—" if is_reused else f"{sample['peak_mib']:.1f}"
            if label == anchor_label:
                bdy_s, bdyuv_s = "+0.00%", "+0.00%"
            elif bd:
                bdy_s = _fmt_bd_pct(bd.get("bd_rate_y_pct"))
                bdyuv_s = _fmt_bd_pct(bd.get("bd_rate_yuv_pct"))
            else:
                bdy_s, bdyuv_s = "—", "—"

            hw = sample.get("hw_stats")
            tu_s = f"{hw['tu_calls_per_ctu']:.1f}" if hw else "—"
            max_tu_s = f"{hw['max_tu_calls_per_ctu']}" if (hw and hw.get("max_tu_calls_per_ctu") is not None) else "—"
            cb_s = f"{hw['cabac_est_calls_per_ctu']:.1f}" if hw else "—"
            ceb_s = f"{hw['cabac_estbit_calls_per_ctu']:.1f}" if hw else "—"
            md_rows.append(
                f"| `{cname}` | {label_col} | {sample['qp']} | {fps_s} | {ram_s} | {sample['bitrate_kbps']:.1f} | {sample['y_psnr_db']:.3f} | {bdy_s} | {bdyuv_s} | {tu_s} | {max_tu_s} | {cb_s} | {ceb_s} |"
            )

    if len(anchor_labels) != 1:
        raise ValueError(f"Inconsistent anchor_label across clips: {anchor_labels}")
    anchor_desc = anchor_labels[0]
    merged["anchor_label"] = anchor_desc

    avg_edabk = summarize_bdrate_accum(bd_accum)
    merged["summary"]["avg_bdrate_vs_edabk"] = avg_edabk
    avg_lines = [
        "",
        f"## Average BD-rate vs {anchor_desc}",
        "",
        "| Config | Avg BD-rate Y | Avg BD-rate YUV | Clips (Y/YUV) |",
        "|---|---:|---:|---:|",
    ]
    for label, entry in avg_edabk.items():
        avg_lines.append(
            f"| `{label}` | {_fmt_bd_pct(entry['avg_bd_rate_y_pct'])} | {_fmt_bd_pct(entry['avg_bd_rate_yuv_pct'])} | {entry['valid_clips_y']}/{entry['valid_clips_yuv']} |"
        )

    avg_x265m = summarize_bdrate_accum(bd_x265m_accum)
    merged["summary"]["avg_bdrate_vs_x265_medium"] = avg_x265m
    if avg_x265m:
        avg_lines.extend([
            "",
            "## Average BD-rate vs x265-medium (1T)",
            "",
            "| Config | Avg BD-rate Y | Avg BD-rate YUV | Clips (Y/YUV) |",
            "|---|---:|---:|---:|",
        ])
        for label, entry in avg_x265m.items():
            avg_lines.append(
                f"| `{label}` | {_fmt_bd_pct(entry['avg_bd_rate_y_pct'])} | {_fmt_bd_pct(entry['avg_bd_rate_yuv_pct'])} | {entry['valid_clips_y']}/{entry['valid_clips_yuv']} |"
            )

    md_lines = [
        f"# Full 90f Benchmark Report (`{merged['commit_sha'][:7]}`)",
        "",
        f"Anchor: `{anchor_desc}`",
        "",
        "| Clip | Config | QP | FPS | Peak MiB | kbps | Y-PSNR (dB) | BD-rate Y | BD-rate YUV | avg TU/CTU | max TU/CTU | CABAC_est/CTU | CABAC_estBit/CTU |",
        "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
    ] + md_rows + avg_lines
    workload = workload_summary(merged["clips"])
    merged["summary"]["workload"] = workload
    md_lines += workload_markdown(workload)
    return merged, md_lines


def file_sha256(path: Path, chunk_size: int = 1024 * 1024) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(chunk_size)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def encoder_metadata(encoder: Path) -> dict:
    """Identify the executable, not just the checkout containing this script."""
    cache = encoder.parent.parent / "CMakeCache.txt"
    option = None
    if encoder.parent.name == "bin" and cache.is_file():
        match = re.search(r"^EDABK_RMD_RECON_REF:BOOL=(ON|OFF)$", cache.read_text(errors="replace"), re.M)
        if match:
            option = match.group(1)
    return {"sha256": file_sha256(encoder), "rmd_recon_ref": option}


def files_equal(path_a: Path, path_b: Path, chunk_size: int = 1024 * 1024) -> bool:
    if path_a.stat().st_size != path_b.stat().st_size:
        return False
    with path_a.open("rb") as fa, path_b.open("rb") as fb:
        while True:
            ca = fa.read(chunk_size)
            cb = fb.read(chunk_size)
            if ca != cb:
                return False
            if not ca:
                return True


def verify_rec_size(rec_path: Path, w: int, h: int, frames: int, context: str):
    if not rec_path.is_file():
        raise RuntimeError(f"Missing recon YUV for {context}: {rec_path}")
    expected_bytes = (w * h * 3 // 2) * frames
    actual_bytes = rec_path.stat().st_size
    if actual_bytes != expected_bytes:
        raise RuntimeError(
            f"Recon size mismatch for {context}: expected {expected_bytes} bytes "
            f"({w}x{h} yuv420p x {frames} frames), got {actual_bytes} bytes"
        )


def verify_hm_decode(hm_dec: str, bs_path: Path, rec_path: Path, dec_yuv: Path):
    p = subprocess.run([hm_dec, "-b", str(bs_path), "-o", str(dec_yuv)], capture_output=True, text=True)
    if p.returncode != 0:
        raise RuntimeError(f"TAppDecoder failed rc={p.returncode}: {(p.stderr or p.stdout).strip()}")
    if not files_equal(dec_yuv, rec_path):
        raise RuntimeError(f"HM decode mismatch for {bs_path} vs {rec_path}")


def find_invalid_rd_metric(run: dict):
    if not isinstance(run, dict):
        return "run"
    for metric in ("bitrate_kbps", "y_psnr_db", "yuv_psnr_db"):
        val = run.get(metric)
        if not isinstance(val, (int, float)) or isinstance(val, bool) or not math.isfinite(val):
            return metric
        if metric == "bitrate_kbps" and val <= 0.0:
            return metric
    return None


def has_valid_rd_metrics(run: dict) -> bool:
    return find_invalid_rd_metric(run) is None


def load_anchor_json(anchor_path: Path, dataset_set: str, entries: list, require_exact_qps=None, *, cfg_sha256=None):
    anchor = json.loads(anchor_path.read_text(encoding="utf-8"))
    if require_exact_qps and cfg_sha256 and anchor.get("cfg_sha256") and anchor["cfg_sha256"] != cfg_sha256:
        raise ValueError(f"Exact anchor cfg_sha256 mismatch in {anchor_path}")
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
        if clip.get("sha256") and aclip.get("sha256") and aclip.get("sha256") != clip.get("sha256"):
            raise ValueError(
                f"Clip '{cname}' sha256 mismatch vs anchor JSON: expected {clip.get('sha256')}, got {aclip.get('sha256')}"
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
                bad_metric = find_invalid_rd_metric(r)
                if bad_metric is not None:
                    raise ValueError(
                        f"Invalid metric '{bad_metric}' for 'edabk-exact (1T)' QP={r.get('qp')} "
                        f"on clip '{cname}' in {anchor_path}"
                    )
    return anchor


def load_fast_anchor(path: Path, dataset: str, entries: list, cfg_hash: str, extra_args: list,
                     label: str, qps: list, build: dict) -> dict:
    """Reuse only a matching Fast profile. Exact anchors may intentionally span tile profiles."""
    anchor = load_anchor_json(path, dataset, entries)
    if anchor.get("dataset_set") != dataset or anchor.get("cfg_sha256") != cfg_hash:
        raise ValueError("Fast anchor dataset or cfg_sha256 mismatch")
    if anchor.get("extra_args") != extra_args:
        raise ValueError("Fast anchor missing or mismatched extra_args (including tile/slice options)")
    source = anchor.get("encoder_build") or {}
    if not source.get("sha256") or not build.get("sha256"):
        raise ValueError("Fast comparison requires both encoder binary SHA-256 hashes")
    if source["sha256"] == build["sha256"]:
        raise ValueError("Fast anchor and candidate use the same encoder binary")
    for entry in entries:
        name = entry["name"]
        clip = anchor["clips"][name]
        if not clip.get("sha256") or clip["sha256"] != entry.get("sha256"):
            raise ValueError(f"Fast anchor missing or mismatched input SHA-256 for {name}")
        runs = find_reusable_runs(clip, label, qps, require_valid_metrics=True)
        if runs is None or len(clip["configs"][label]) != len(qps):
            raise ValueError(f"Fast anchor profile, QPs or metrics mismatch for {name} / {label}")
        clip["configs"][label] = runs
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
X265_RUNNER = "x265-cli"
X265_WRITE_RECON = True
X265_REUSE_CHECKS = {
    "expected_x265_info": X265_INFO_ENABLED,
    "expected_x265_runner": X265_RUNNER,
    "expected_x265_recon": X265_WRITE_RECON,
    "require_valid_metrics": True,
}


def resolve_executable(name: str) -> str:
    if not name:
        return ""
    if os.path.sep in name or (os.path.altsep and os.path.altsep in name):
        if os.path.isfile(name) and os.access(name, os.X_OK):
            return str(Path(name).resolve())
        return ""
    found = shutil.which(name)
    return str(Path(found).resolve()) if found else ""


def format_x265_fps(fps) -> str:
    if isinstance(fps, bool):
        raise ValueError(f"Invalid fps: {fps}")
    if isinstance(fps, int):
        return f"{fps}/1"
    if isinstance(fps, float):
        return f"{int(fps)}/1" if fps.is_integer() else str(fps)
    s = str(fps).strip()
    try:
        v = float(s)
    except ValueError:
        return s
    return f"{int(v)}/1" if (v.is_integer() and "/" not in s) else s


def build_x265_cmd(
    x265_bin: str,
    yuv: Path,
    w: int,
    h: int,
    fps,
    frames: int,
    preset: str,
    qp: int,
    single_thread: bool,
    bs_path: Path,
    rec_path: Path,
) -> list:
    cmd = [
        x265_bin,
        "--input", str(yuv),
        "--input-res", f"{w}x{h}",
        "--input-csp", "i420",
        "--input-depth", "8",
        "--fps", format_x265_fps(fps),
        "--frames", str(frames),
        "--output-depth", "8",
        "--preset", preset,
        "--tune", "psnr",
        "--qp", str(qp),
        "--aq-mode", "0",
        "--ipratio", "1.0",
        "--keyint", "1",
        "--min-keyint", "1",
        "--repeat-headers",
        "--no-info",
        "--no-progress",
        "--log-level", "error",
    ]
    if single_thread:
        cmd.extend(["--pools", "none", "--frame-threads", "1", "--no-wpp"])
    cmd.extend(["--recon", str(rec_path), "--output", str(bs_path)])
    return cmd


def build_x265_candidates(presets: list, qps: list) -> list:
    mt_qps = [32] if 32 in qps else [qps[len(qps) // 2]]
    candidates = [(f"x265-{p} (1T)", "x265", p, True, qps) for p in presets]
    candidates.append(("x265-medium (MT)", "x265", "medium", False, mt_qps))
    return candidates


def find_reusable_runs(
    anchor_clip: dict,
    label: str,
    required_qps: list,
    expected_x265_info=None,
    expected_x265_runner=None,
    expected_x265_recon=None,
    require_valid_metrics: bool = False,
):
    configs = anchor_clip.get("configs", {})
    runs = configs.get(label)
    if not isinstance(runs, list):
        return None
    by_qp = {r.get("qp"): dict(r) for r in runs if isinstance(r, dict) and "qp" in r}
    if any(qp not in by_qp for qp in required_qps):
        return None
    reused = [by_qp[qp] for qp in required_qps]
    for r in reused:
        if expected_x265_info is not None:
            if "x265_info" not in r or type(r["x265_info"]) is not bool or r["x265_info"] is not expected_x265_info:
                return None
        if expected_x265_runner is not None:
            if type(r.get("x265_runner")) is not str or r.get("x265_runner") != expected_x265_runner:
                return None
        if expected_x265_recon is not None:
            if "x265_recon" not in r or type(r["x265_recon"]) is not bool or r["x265_recon"] is not expected_x265_recon:
                return None
        if require_valid_metrics and not has_valid_rd_metrics(r):
            return None
    return reused


def write_points_csv(path: Path, report: dict) -> None:
    rows = []
    anchor = report.get("fast_anchor", {})
    for name, clip in report["clips"].items():
        for label, runs in clip["configs"].items():
            reused = label in clip.get("reused_configs", [])
            source = {}
            if label == anchor.get("label"):
                source = anchor
            elif not reused and label.startswith("edabk-"):
                source = report
            build = source.get("encoder_build") or {}
            stats_build = source.get("stats_build") or {}
            for run in runs:
                row = dict(dataset_set=report["dataset_set"], clip=name, config=label, reused=reused,
                           sha256=clip.get("sha256"), cfg_sha256=report.get("cfg_sha256") if build else None,
                           encoder_sha256=build.get("sha256"), rmd_recon_ref=build.get("rmd_recon_ref"),
                           stats_encoder_sha256=stats_build.get("sha256") if run.get("hw_stats") else None)
                row.update({k: v for k, v in run.items() if k != "hw_stats"})
                for key, value in (run.get("hw_stats") or {}).items():
                    if isinstance(value, dict):
                        row.update({f"{key}_{size}": count for size, count in value.items()})
                    else:
                        row[key] = value
                rows.append(row)
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=list(dict.fromkeys(k for row in rows for k in row)))
        writer.writeheader()
        writer.writerows(rows)


def workload_summary(clips: dict, paired_labels: tuple[str, str] | None = None) -> dict:
    """Pool measured CTUs only. Missing counters in legacy reports are not zeroes."""
    groups = {}
    for name, clip in clips.items():
        for label, runs in clip["configs"].items():
            for run in runs:
                hw = run.get("hw_stats")
                if hw and hw.get("ctus", 0) > 0:
                    groups.setdefault(label, []).append((name, run["qp"], hw))
    if paired_labels:
        # Stats QPs are optional. Do not compare a full sweep to a subset.
        common = set.intersection(*({(name, qp) for name, qp, _ in groups.get(label, [])}
                                    for label in paired_labels))
        for label in paired_labels:
            groups[label] = [p for p in groups.get(label, []) if p[:2] in common]

    summary = {}
    for label, points in groups.items():
        if not points:
            continue
        stats = [hw for _, _, hw in points]
        ctus = sum(s["ctus"] for s in stats)
        item = {"points": len(points), "qps": sorted({q for _, q, _ in points}), "ctus": ctus}
        for key in ("tu_calls", "rdoq_calls", "tu_samples", "satd_samples"):
            if all(key in s for s in stats):
                item[key + "_per_ctu"] = sum(s[key] for s in stats) / ctus
        for key in ("stage1_satd_per_ctu", "late_satd_per_ctu"):
            if all(key in s for s in stats):
                item[key] = sum(s[key] * s["ctus"] for s in stats) / ctus
        for key in ("max_tu_calls_per_ctu", "max_tu_samples_per_ctu", "max_satd_samples_per_ctu",
                    "max_cabac_bins_per_ctu", "max_cabac_bytes_per_ctu"):
            if all(s.get(key) is not None for s in stats):
                item[key] = max(s[key] for s in stats)
        if "max_tu_samples_per_ctu" in item:
            clip, qp, _ = max(points, key=lambda p: p[2]["max_tu_samples_per_ctu"])
            item["peak_tu_samples_clip"] = clip
            item["peak_tu_samples_qp"] = qp
        summary[label] = item
    return summary


def workload_markdown(summary: dict) -> list[str]:
    if not summary:
        return []
    lines = ["", "## Workload across measured QPs (CTU-weighted means)", "",
             "| Config | Points | QPs | TU/CTU | RDOQ/CTU | SATD early / late per CTU | TQ samples/CTU | Peak TQ (clip, QP) | Max bins / bytes per CTU |",
             "|---|---:|---|---:|---:|---:|---:|---|---:|"]
    for label, item in summary.items():
        def avg(key):
            return f"{item[key]:.2f}" if key in item else "—"

        peak = "—"
        if "max_tu_samples_per_ctu" in item:
            peak = f"{item['max_tu_samples_per_ctu']} ({item['peak_tu_samples_clip']}, {item['peak_tu_samples_qp']})"
        lines.append(
            f"| `{label}` | {item['points']} | {', '.join(map(str, item['qps']))} | {avg('tu_calls_per_ctu')} "
            f"| {avg('rdoq_calls_per_ctu')} | {avg('stage1_satd_per_ctu')} / {avg('late_satd_per_ctu')} "
            f"| {avg('tu_samples_per_ctu')} | {peak} | {item.get('max_cabac_bins_per_ctu', '—')} / "
            f"{item.get('max_cabac_bytes_per_ctu', '—')} |"
        )
    return lines


def main() -> int:
    parser = argparse.ArgumentParser(description="Standardized CPU/RAM/BD-rate/HW-load benchmark for edabk-hevc.")
    parser.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    parser.add_argument("--set", dest="dataset_set", choices=["quick_9f", "full_90f", "screen_content_9f", "4k_evaluation"], default="quick_9f")
    parser.add_argument("--encoder", default=str(DEFAULT_ENCODER))
    parser.add_argument("--stats-encoder", default="", help="Optional EDABK_ENABLE_BENCH_COUNTERS=ON binary")
    parser.add_argument("--stats-qps", default="", help="Optional comma-separated QPs to run --stats-encoder on (default: all --qps)")
    parser.add_argument("--hm-decoder", default=find_default_hm_decoder())
    parser.add_argument("--no-verify-decode", action="store_true", help="Skip TAppDecoder byte-exact check for edabk and x265")
    parser.add_argument("--cfg", default=str(DEFAULT_CFG))
    parser.add_argument("--qps", default="22,27,32,37")
    parser.add_argument("--modes", default="exact", help="Comma-separated edabk modes (exact,fast)")
    parser.add_argument("--presets", default="ultrafast,medium,slow")
    parser.add_argument("--x265-bin", default="x265", help="Standalone x265 CLI binary path or command name")
    parser.add_argument("--clips", default="", help="Optional comma-separated clip name filter")
    parser.add_argument("--no-x265", action="store_true")
    parser.add_argument(
        "--anchor-json",
        default="",
        help="Optional anchor benchmark JSON (e.g. docs/reports/data/gen1-full90f-results.json) to reuse exact/x265 results",
    )
    parser.add_argument("--extra-args", default="", help="Extra CLI arguments appended to EncApp invocations")
    parser.add_argument("--config-suffix", default="", help="Optional suffix appended to edabk config labels")
    parser.add_argument("--fast-anchor-json", help="Use a previous Fast JSON from a different binary as the BD-rate anchor "
                        "(same input, cfg, suffix, extra arguments and QPs)")
    parser.add_argument("--csv-out", help="Write one row per clip, configuration and QP")
    parser.add_argument("--json-out", default="")
    parser.add_argument("--md-out", default="")
    args = parser.parse_args()
    if args.anchor_json and args.fast_anchor_json:
        parser.error("--anchor-json and --fast-anchor-json cannot be used together")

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
    if not hm_dec and not args.no_verify_decode:
        print("ERROR: Set --hm-decoder or explicitly skip verification with --no-verify-decode", file=sys.stderr)
        return 2
    if hm_dec:
        if not os.path.isfile(hm_dec):
            print(f"ERROR: Missing hm-decoder: {hm_dec}", file=sys.stderr)
            return 2
        hm_dec = str(Path(hm_dec).resolve())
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

    try:
        qps = [int(q.strip()) for q in args.qps.split(",") if q.strip()]
        stats_qps = {int(q.strip()) for q in args.stats_qps.split(",") if q.strip()}
    except ValueError:
        parser.error("QP lists must contain integers")
    if not qps or len(set(qps)) != len(qps) or any(q < 0 or q > 51 for q in qps):
        parser.error("--qps requires distinct QPs in [0, 51]")
    if not stats_qps.issubset(qps):
        parser.error("--stats-qps must be a subset of --qps")
    modes = [m.strip().lower() for m in args.modes.split(",") if m.strip()]
    if not modes:
        print("ERROR: --modes is empty", file=sys.stderr)
        return 2
    presets = [p.strip() for p in args.presets.split(",") if p.strip()]
    try:
        extra_enc_args = validate_extra_enc_args(shlex.split(args.extra_args) if args.extra_args else [])
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    for m in modes:
        if m not in ("exact", "fast"):
            print(f"ERROR: Invalid mode '{m}' (expected exact or fast)", file=sys.stderr)
            return 2

    cfg_sha256 = file_sha256(cfg)
    build = encoder_metadata(enc)
    stats_build = encoder_metadata(stats_enc) if stats_enc else None
    if (stats_build and build["rmd_recon_ref"] and stats_build["rmd_recon_ref"]
            and build["rmd_recon_ref"] != stats_build["rmd_recon_ref"]):
        parser.error("Release and Stats have different EDABK_RMD_RECON_REF settings")
    anchor_data = None
    if anchor_path:
        try:
            anchor_data = load_anchor_json(
                anchor_path,
                args.dataset_set,
                entries,
                require_exact_qps=(qps if "exact" not in modes else None),
                cfg_sha256=cfg_sha256,
            )
        except (ValueError, json.JSONDecodeError) as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2

    for clip in entries:
        # Encoder processes run in temporary directories.
        clip["file"] = str(Path(clip["file"]).resolve())
        anchor_clip = anchor_data["clips"][clip["name"]] if anchor_data else {}
        expected = clip.get("sha256") or anchor_clip.get("sha256")
        if expected or args.json_out or args.csv_out or args.fast_anchor_json:
            try:
                actual = file_sha256(Path(clip["file"]))
            except OSError as exc:
                print(f"ERROR: {exc}", file=sys.stderr)
                return 2
            if expected and actual != expected:
                print(f"ERROR: Clip '{clip['name']}' sha256 mismatch: expected {expected}, got {actual}", file=sys.stderr)
                return 2
            clip["sha256"] = actual

    fast_anchor = None
    fast_label = f"edabk-fast{args.config_suffix} (1T)"
    baseline_label = f"edabk-fast-baseline{args.config_suffix} (1T)"
    if args.fast_anchor_json:
        if "fast" not in modes:
            parser.error("--fast-anchor-json requires fast in --modes")
        try:
            fast_anchor = load_fast_anchor(Path(args.fast_anchor_json), args.dataset_set, entries,
                                           cfg_sha256, extra_enc_args, fast_label, qps, build)
        except (OSError, ValueError) as exc:
            parser.error(str(exc))

    x265_bin = ""
    x265_candidates_template = build_x265_candidates(presets, qps) if not args.no_x265 else []
    if x265_candidates_template:
        needs_x265_bin = anchor_data is None
        if not needs_x265_bin:
            for clip in entries:
                aclip = anchor_data["clips"][clip["name"]]
                for label, _kind, _preset, _st, req_qps in x265_candidates_template:
                    if find_reusable_runs(aclip, label, req_qps, **X265_REUSE_CHECKS) is None:
                        needs_x265_bin = True
                        break
                if needs_x265_bin:
                    break
        if needs_x265_bin:
            x265_bin = resolve_executable(args.x265_bin)
            if not x265_bin:
                print(f"ERROR: Missing x265 binary: {args.x265_bin}", file=sys.stderr)
                return 2

    with tempfile.TemporaryDirectory(prefix="edabk_bench_") as tmp_str:
        work = Path(tmp_str)

        # Warm-up 1 frame on first clip at QP 32
        first = entries[0]
        wdir = work / "warmup"
        wdir.mkdir()
        run_timed([enc, "-c", cfg, "-fs", "0", "-i", first["file"], "-wdt", first["width"], "-hgt", first["height"],
                   "-fr", first["fps"], "-f", 1, "-q", 32, f"--mode={modes[0]}"] + extra_enc_args + ["-b", wdir / "w.bin", "-o", ""], wdir)
        if x265_bin:
            run_timed(
                build_x265_cmd(
                    x265_bin,
                    Path(first["file"]),
                    first["width"],
                    first["height"],
                    first["fps"],
                    1,
                    "ultrafast",
                    32,
                    True,
                    wdir / "w_x265.bin",
                    wdir / "w_x265.yuv",
                ),
                wdir,
            )
        shutil.rmtree(wdir, ignore_errors=True)

        git_commit = get_git_commit()
        compiler_ver = get_compiler_version(enc)

        report = {
            "dataset_set": args.dataset_set,
            "git_commit": git_commit,
            "compiler": compiler_ver,
            "modes": modes,
            "qps": qps,
            "encoder": str(enc),
            "encoder_build": build,
            "stats_build": stats_build,
            "extra_args": extra_enc_args,
            "hm_decode_new_runs": bool(hm_dec),
            "cfg_sha256": cfg_sha256,
            "stats_encoder": str(stats_enc) if stats_enc else None,
            "anchor_json": str(anchor_path) if anchor_path else None,
            "x265_info": None if args.no_x265 else X265_INFO_ENABLED,
            "x265_runner": None if args.no_x265 else X265_RUNNER,
            "x265_recon": None if args.no_x265 else X265_WRITE_RECON,
            "clips": {},
            "summary": {},
        }

        if fast_anchor:
            report["fast_anchor"] = {
                "label": baseline_label,
                "git_commit": fast_anchor.get("git_commit"),
                "encoder_build": fast_anchor.get("encoder_build"),
                "stats_build": fast_anchor.get("stats_build"),
            }

        md_rows = []
        anchor_labels = []
        bd_accum = {}
        bd_x265m_accum = {}
        for clip in entries:
            cname = clip["name"]
            yuv = Path(clip["file"])
            w, h, fps, frames = clip["width"], clip["height"], clip["fps"], clip["frames"]
            clip_res = {
                "width": w,
                "height": h,
                "fps": fps,
                "frames": frames,
                "configs": {},
                "bdrate_vs_edabk": {},
                "bdrate_vs_x265_medium": {},
            }
            if clip.get("sha256"):
                clip_res["sha256"] = clip["sha256"]
            anchor_clip = anchor_data["clips"][cname] if anchor_data else None
            reused_configs = []
            if fast_anchor:
                clip_res["configs"][baseline_label] = fast_anchor["clips"][cname]["configs"][fast_label]
                reused_configs.append(baseline_label)

            if anchor_clip and "exact" not in modes:
                reused_exact = find_reusable_runs(
                    anchor_clip, "edabk-exact (1T)", qps, require_valid_metrics=True
                )
                if reused_exact is not None:
                    clip_res["configs"]["edabk-exact (1T)"] = reused_exact
                    reused_configs.append("edabk-exact (1T)")
                    print(f"[{cname} {w}x{h}] {'edabk-exact (1T)':18s}: reused from anchor JSON ({len(reused_exact)} QPs)", flush=True)

            cfgs_to_run = [(f"edabk-{m}{args.config_suffix} (1T)", "edabk", m, True, qps) for m in modes]
            if not args.no_x265:
                for label, kind, preset, single_thread, req_qps in x265_candidates_template:
                    reused_x265 = (
                        find_reusable_runs(anchor_clip, label, req_qps, **X265_REUSE_CHECKS)
                        if anchor_clip
                        else None
                    )
                    if reused_x265 is not None:
                        clip_res["configs"][label] = reused_x265
                        reused_configs.append(label)
                        print(f"[{cname} {w}x{h}] {label:18s}: reused from anchor JSON ({len(reused_x265)} QPs)", flush=True)
                    else:
                        cfgs_to_run.append((label, kind, preset, single_thread, req_qps))

            if reused_configs:
                clip_res["reused_configs"] = reused_configs

            for label, kind, preset, single_thread, run_qps in cfgs_to_run:
                runs = []
                for qp in run_qps:
                    with tempfile.TemporaryDirectory(dir=work, prefix="run_") as rdir_str:
                        rdir = Path(rdir_str)
                        bs = rdir / "out.hevc"
                        rec = rdir / "rec.yuv"
                        hw_stats = None

                        if kind == "edabk":
                            cmd = [enc, "-c", cfg, "-fs", "0", "-i", yuv, "-wdt", w, "-hgt", h, "-fr", fps, "-f", frames, "-q", qp,
                                   f"--mode={preset}"] + extra_enc_args + ["-b", bs, "-o", rec]
                        else:
                            cmd = build_x265_cmd(
                                x265_bin, yuv, w, h, fps, frames, preset, qp, single_thread, bs, rec
                            )

                        elapsed, peak_mib, _ = run_timed(cmd, rdir)
                        verify_rec_size(rec, w, h, frames, f"{cname} {label} QP={qp}")
                        if hm_dec:
                            verify_hm_decode(hm_dec, bs, rec, rdir / "hm_dec.yuv")

                        if kind == "edabk" and stats_enc is not None and (not stats_qps or qp in stats_qps):
                            sdir = rdir / "stats_run"
                            sdir.mkdir()
                            scmd = [stats_enc, "-c", cfg, "-fs", "0", "-i", yuv, "-wdt", w, "-hgt", h, "-fr", fps, "-f", frames, "-q", qp,
                                    f"--mode={preset}"] + extra_enc_args + ["-b", sdir / "s.hevc", "-o", sdir / "rec.yuv"]
                            _, _, sout = run_timed(scmd, sdir)
                            stats_bs = sdir / "s.hevc"
                            if not files_equal(stats_bs, bs):
                                raise RuntimeError(
                                    f"Stats-encoder bitstream mismatch for {cname} {label} QP={qp}"
                                )
                            if not files_equal(sdir / "rec.yuv", rec):
                                raise RuntimeError(f"Stats-encoder reconstruction mismatch for {cname} {label} QP={qp}")
                            hw_stats = parse_bench_stats(sout)
                            if hw_stats is None:
                                raise RuntimeError(
                                    f"Missing BenchStats output from --stats-encoder for {cname} {label} QP={qp}"
                                )

                        bs_bytes = bs.stat().st_size
                        bitrate_kbps = (bs_bytes * 8.0) / (frames / float(fps)) / 1000.0
                        enc_fps = frames / max(elapsed, 1e-6)
                        y_psnr, yuv_psnr = compute_psnr(yuv, rec, w, h)
                        ssim_val = compute_ssim(yuv, rec, w, h)
                        row = {
                            "qp": qp,
                            "elapsed_s": round(elapsed, 3),
                            "fps": round(enc_fps, 2),
                            "peak_mib": round(peak_mib, 1),
                            "bytes": bs_bytes,
                            "bitrate_kbps": bitrate_kbps,
                            "y_psnr_db": y_psnr,
                            "yuv_psnr_db": yuv_psnr,
                        }
                        if ssim_val is not None:
                            row["ssim"] = ssim_val
                        if kind == "edabk":
                            row["bitstream_sha256"] = file_sha256(bs)
                            row["recon_sha256"] = file_sha256(rec)
                        if hw_stats:
                            row["hw_stats"] = hw_stats
                        if kind == "x265":
                            row["x265_info"] = X265_INFO_ENABLED
                            row["x265_runner"] = X265_RUNNER
                            row["x265_recon"] = X265_WRITE_RECON
                        runs.append(row)
                        hw_str = ""
                        if hw_stats:
                            max_tu = hw_stats["max_tu_calls_per_ctu"]
                            max_tu_str = f" maxTU/CTU={max_tu}" if max_tu is not None else ""
                            rmd_str = (
                                f" RMD/CTU={hw_stats['rmd_calls_per_ctu']:.1f}"
                                f" SATD_pels/CTU={hw_stats['satd_samples_per_ctu']:.0f}"
                                f" maxSATD/CTU={hw_stats['max_satd_samples_per_ctu']}"
                                f" TU_pels/CTU={hw_stats['tu_samples_per_ctu']:.0f}"
                                if "rmd_calls_per_ctu" in hw_stats else ""
                            )
                            if "rmd_candidates_per_pu" in hw_stats:
                                rmd_str += f" RMD_cands/PU={hw_stats['rmd_candidates_per_pu']:.2f} maxCands/PU={hw_stats['max_rmd_candidates_per_pu']}"
                            cabac_str = (
                                f" CABAC_bins/CTU={hw_stats['cabac_bins_per_ctu']:.1f}"
                                f" maxBins/CTU={hw_stats['max_cabac_bins_per_ctu']}"
                                f" maxBytes/CTU={hw_stats['max_cabac_bytes_per_ctu']}"
                                if "cabac_bins_per_ctu" in hw_stats else ""
                            )
                            tile_str = (
                                f" TileImb(TU/SATD/Bins)={hw_stats['tile_tu_imbalance']:.2f}/{hw_stats['tile_satd_imbalance']:.2f}/{hw_stats['tile_bins_imbalance']:.2f}"
                                if ("tiles" in hw_stats and hw_stats["tiles"] > 1) else ""
                            )
                            hw_str = (
                                f" | TU/CTU={hw_stats['tu_calls_per_ctu']:.1f}"
                                f"{max_tu_str}"
                                f" RDOQ/CTU={hw_stats['rdoq_calls_per_ctu']:.1f}"
                                f"{rmd_str}"
                                f"{cabac_str}"
                                f"{tile_str}"
                                f" CABAC_est/CTU={hw_stats['cabac_est_calls_per_ctu']:.1f}"
                                f" CABAC_estBit/CTU={hw_stats['cabac_estbit_calls_per_ctu']:.1f}"
                            )
                        ssim_str = f" SSIM={ssim_val:.5f}" if ssim_val is not None else ""
                        print(f"[{cname} {w}x{h}] {label:18s} QP={qp}: {elapsed:6.3f}s ({enc_fps:6.2f} fps) | {peak_mib:5.1f} MiB | {bitrate_kbps:9.1f} kbps | Y={y_psnr:.3f}dB{ssim_str}{hw_str}", flush=True)
                clip_res["configs"][label] = runs

            anchor_label = baseline_label if fast_anchor else resolve_anchor_label(
                clip_res["configs"], modes, args.config_suffix, anchor_data is not None
            )
            if anchor_label not in anchor_labels:
                anchor_labels.append(anchor_label)
            clip_res["anchor_label"] = anchor_label
            raw_edabk = compute_bdrate_vs_anchor(clip_res["configs"], anchor_label, round_digits=None)
            clip_res["bdrate_vs_edabk"] = round_bdrate_map(raw_edabk)
            for label, bd_pair in raw_edabk.items():
                accumulate_bdrate(bd_accum, label, bd_pair["bd_rate_y_pct"], bd_pair["bd_rate_yuv_pct"], bd_pair.get("bd_rate_ssim_pct"))

            reused_set = set(reused_configs)
            for label, runs in clip_res["configs"].items():
                if label == anchor_label:
                    bd_y, bd_yuv = 0.0, 0.0
                elif label in raw_edabk:
                    bd_y = raw_edabk[label]["bd_rate_y_pct"]
                    bd_yuv = raw_edabk[label]["bd_rate_yuv_pct"]
                else:
                    bd_y = bd_yuv = None

                sample = next((r for r in runs if r["qp"] == 32), runs[0])
                hw = sample.get("hw_stats")
                is_reused = label in reused_set
                label_col = f"`{label}` (reused)" if is_reused else f"`{label}`"
                fps_s = "—" if is_reused else f"{sample['fps']:.2f}"
                ram_s = "—" if is_reused else f"{sample['peak_mib']:.1f}"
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
                md_rows.append(
                    f"| `{cname}` | {label_col} | {sample['qp']} | {fps_s} | {ram_s} | {sample['bitrate_kbps']:.1f} | {sample['y_psnr_db']:.3f} | {bd_y_str} | {bd_yuv_str} | {tu_s} | {max_tu_s} | {rq_s} | {rmd_s} | {satd_s} | {max_satd_s} | {tup_s} | {cb_s} | {ceb_s} |"
                )

            raw_x265m = compute_bdrate_vs_anchor(clip_res["configs"], "x265-medium (1T)", round_digits=None)
            clip_res["bdrate_vs_x265_medium"] = round_bdrate_map(raw_x265m)
            for lbl, bd_pair in raw_x265m.items():
                accumulate_bdrate(bd_x265m_accum, lbl, bd_pair["bd_rate_y_pct"], bd_pair["bd_rate_yuv_pct"], bd_pair.get("bd_rate_ssim_pct"))

            report["clips"][cname] = clip_res

        anchor_desc = ", ".join(anchor_labels) if anchor_labels else "anchor"
        md_lines = [
            f"# Benchmark (`{args.dataset_set}`, `{enc.name}`)",
            "",
            f"Commit: `{git_commit}`, Compiler: `{compiler_ver}`, Anchor: `{anchor_desc}`",
            f"EDABK_RMD_RECON_REF = `{build['rmd_recon_ref'] or 'unknown'}`, encoder SHA-256 = `{build['sha256']}`",
            "",
            "| Clip | Config | QP | FPS | Peak MiB | kbps | Y-PSNR (dB) | BD-rate Y vs anchor | BD-rate YUV vs anchor | avg TU/CTU | max TU/CTU | RDOQ/CTU | RMD/CTU | SATD_pels/CTU | max_SATD_pels/CTU | TU_pels/CTU | CABAC_est/CTU | CABAC_estBit/CTU |",
            "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
        ] + md_rows

        avg_bd = summarize_bdrate_accum(bd_accum)
        print(f"\n=== AVERAGE BD-RATE vs {anchor_desc} ===")
        for label, entry in avg_bd.items():
            my_s = f"{entry['avg_bd_rate_y_pct']:+.2f}%" if entry["avg_bd_rate_y_pct"] is not None else "—"
            myuv_s = f"{entry['avg_bd_rate_yuv_pct']:+.2f}%" if entry["avg_bd_rate_yuv_pct"] is not None else "—"
            mssim_s = f", SSIM={entry['avg_bd_rate_ssim_pct']:+.2f}% (n={entry['valid_clips_ssim']})" if entry.get("avg_bd_rate_ssim_pct") is not None else ""
            print(f"  {label:20s}: Y={my_s} (n={entry['valid_clips_y']}), YUV={myuv_s} (n={entry['valid_clips_yuv']}){mssim_s}")
        report["summary"]["avg_bdrate_vs_edabk"] = avg_bd

        avg_bd_x265m = summarize_bdrate_accum(bd_x265m_accum)
        if avg_bd_x265m:
            print("\n=== AVERAGE BD-RATE vs x265-medium (1T) ===")
            for label, entry in avg_bd_x265m.items():
                my_s = f"{entry['avg_bd_rate_y_pct']:+.2f}%" if entry["avg_bd_rate_y_pct"] is not None else "—"
                myuv_s = f"{entry['avg_bd_rate_yuv_pct']:+.2f}%" if entry["avg_bd_rate_yuv_pct"] is not None else "—"
                mssim_s = f", SSIM={entry['avg_bd_rate_ssim_pct']:+.2f}% (n={entry['valid_clips_ssim']})" if entry.get("avg_bd_rate_ssim_pct") is not None else ""
                print(f"  {label:20s}: Y={my_s} (n={entry['valid_clips_y']}), YUV={myuv_s} (n={entry['valid_clips_yuv']}){mssim_s}")
        report["summary"]["avg_bdrate_vs_x265_medium"] = avg_bd_x265m

        pair = (baseline_label, fast_label) if fast_anchor else None
        workload = workload_summary(report["clips"], pair)
        report["summary"]["workload"] = workload
        if fast_anchor:
            matched = workload.get(fast_label, {}).get("points", 0)
            note = f"Fast workload uses {matched}/{len(entries) * len(qps)} clip/QP pairs with Stats on both builds."
            md_lines.extend(["", note])
            print(note)
        if avg_bd:
            md_lines.extend(["", f"## Average BD-rate vs {anchor_desc}", "",
                             "| Config | BD-Y | BD-YUV | BD-SSIM |", "|---|---:|---:|---:|"])
            for label, item in avg_bd.items():
                md_lines.append(f"| `{label}` | {_fmt_bd_pct(item['avg_bd_rate_y_pct'])} "
                                f"| {_fmt_bd_pct(item['avg_bd_rate_yuv_pct'])} "
                                f"| {_fmt_bd_pct(item.get('avg_bd_rate_ssim_pct'))} |")
        md_lines += workload_markdown(workload)
        if args.csv_out:
            write_points_csv(Path(args.csv_out), report)
        if args.json_out:
            Path(args.json_out).write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf-8")
        if args.md_out:
            Path(args.md_out).write_text("\n".join(md_lines) + "\n", encoding="utf-8")

    return 0


if __name__ == "__main__":
    sys.exit(main())
