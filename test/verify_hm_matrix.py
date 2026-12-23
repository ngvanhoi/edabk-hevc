#!/usr/bin/env python3
"""
Extended HM Bit-Exact Parity Matrix for edabk-hevc.

Compares standalone EncApp byte-for-byte (str.bin, rec.yuv, and TAppDecoderStatic decode)
against an external HM reference encoder across:
  - QP sweep (52 cases): QP 0..51
  - CU/TU geometry matrix (56 cases): MaxPartitionDepth 1..4, QuadtreeTULog2Min/MaxSize, TUMaxDepthIntra
  - Pruned 8-flag coding tool Cartesian product (96 cases): RDOQ, RDOQTS, TransformSkip,
    TransformSkipFast, SignHideFlag, SAO, SAOLcuBoundary, Deblocking (LoopFilterDisable)
  - Edge & stress cases: non-64 dims w/ ConfWin=1, DR=0/1/2, ReWriteParamSetsFlag=0,
    StrongIntraSmoothing=0, LoopFilterOffsetInPPS=0, Beta/Tc offsets, TestSAODisableAtPictureLevel=1,
    FastUDIUseMPMEnabled=0, CabacZeroWordPadding=0, 17-frame POC progression, Depth=3 + TS + SAO.

Expected HM-rejected cases (configurations rejected by HM itself) are tracked explicitly and do not
mask real parity failures. Exits 0 iff 0 parity mismatches and 0 unexpected rejections occur.
"""

import argparse
import hashlib
import json
import os
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
import subprocess

EDABK_ROOT = Path(__file__).resolve().parent.parent


def find_default_hm_bin(name: str, env_var: str) -> str:
    env_val = os.environ.get(env_var, "")
    if env_val and os.path.isfile(env_val):
        return env_val
    candidates = [
        EDABK_ROOT.parent / "HM/bin" / f"{name}Static",
        EDABK_ROOT.parent / "HEVC_reference_software/bin" / f"{name}Static",
    ]
    for p in candidates:
        if p.is_file():
            return str(p)
    return ""


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def make_mixed_yuv(w: int, h: int, frames: int, seed: int = 13) -> bytes:
    out = bytearray()
    cw, ch = w // 2, h // 2
    for fr in range(frames):
        y_plane = bytearray(w * h)
        u_plane = bytearray(cw * ch)
        v_plane = bytearray(cw * ch)
        shift = fr * 11
        for y in range(h):
            for x in range(w):
                if (x // 16 + y // 16) % 2 == 0 and x < w // 2:
                    val = 232 if ((x % 4 == 0) or (y % 4 == 0)) else 24
                elif x >= w // 2 and y >= h // 2:
                    val = 210 if ((x + y + fr) % 2 == 0) else 38
                else:
                    val = (48 + x * 3 + y * 5 + shift) % 216
                y_plane[y * w + x] = max(0, min(255, val))

        for cy in range(ch):
            for cx in range(cw):
                if cx < cw // 2 and cy < ch // 2:
                    u_val = 128 + ((cx + cy + fr) % 17) - 8
                    v_val = 128 - ((cx + cy + fr) % 17) + 8
                else:
                    u_val = (88 + cx * 5 + cy * 3 + fr * 9) % 256
                    v_val = (168 - cx * 3 + cy * 5 + fr * 7) % 256
                u_plane[cy * cw + cx] = max(0, min(255, u_val))
                v_plane[cy * cw + cx] = max(0, min(255, v_val))

        out.extend(y_plane)
        out.extend(u_plane)
        out.extend(v_plane)
    return bytes(out)


def run_cmd(cmd, cwd: Path):
    proc = subprocess.run(
        [str(x) for x in cmd],
        cwd=str(cwd),
        capture_output=True,
        text=True,
        timeout=120,
    )
    return proc.returncode, proc.stdout, proc.stderr


def run_parity_case(spec, work: Path, ed_enc: str, hm_enc: str, hm_dec: str, cfg: str):
    cid, group, desc, yuv_path, w, h, frames, qp, ed_extra, hm_extra, expected_hm_reject = spec
    d = work / cid
    d.mkdir(parents=True, exist_ok=True)
    ed_bin = d / "ed.bin"
    ed_rec = d / "ed_rec.yuv"
    hm_bin = d / "hm.bin"
    hm_rec = d / "hm_rec.yuv"
    dec_rec = d / "dec_rec.yuv"

    base = [
        "-c", cfg,
        "-i", str(yuv_path),
        "-wdt", str(w),
        "-hgt", str(h),
        "-fr", "30",
        "-f", str(frames),
        "-q", str(qp),
    ]

    rc_ed, _, err_ed = run_cmd([ed_enc] + base + list(ed_extra) + ["-b", ed_bin, "-o", ed_rec], d)
    rc_hm, out_hm, err_hm = run_cmd([hm_enc] + base + list(hm_extra) + ["-b", hm_bin, "-o", hm_rec], d)

    status = "PASS"
    reason = "bit-exact str.bin, rec.yuv & HM decode"
    documented_reject = (expected_hm_reject and rc_hm != 0 and
                         "Intra period must be larger than GOP size for periodic IDR pictures" in out_hm + err_hm)
    if rc_ed != 0:
        status = "FAIL"
        reason = f"EncApp failed rc={rc_ed}: {err_ed.strip()}"
    elif rc_hm != 0 and not documented_reject:
        status = "FAIL"
        reason = f"unexpected HM error hm_rc={rc_hm}: {(err_hm or out_hm).strip()[-180:]}"
    else:
        rc_dec, out_dec, err_dec = run_cmd([hm_dec, "-b", ed_bin, "-o", dec_rec], d)
        if rc_dec != 0:
            status = "FAIL"
            reason = f"HM decoder failed rc={rc_dec}: {(err_dec or out_dec).strip()}"
        elif sha256_file(ed_rec) != sha256_file(dec_rec):
            status = "FAIL"
            reason = "EncApp reconstruction differs from HM decoder"
        elif documented_reject:
            status = "EXPECTED_HM_REJECT"
            reason = "HM rejects periodic IDR with IntraPeriod=1. EncApp reconstruction matches HM decode."
        else:
            ed_b_sha = sha256_file(ed_bin)
            hm_b_sha = sha256_file(hm_bin)
            ed_r_sha = sha256_file(ed_rec)
            hm_r_sha = sha256_file(hm_rec)
            if ed_b_sha != hm_b_sha or ed_r_sha != hm_r_sha:
                status = "FAIL"
                reason = f"MISMATCH bin={ed_b_sha == hm_b_sha} rec={ed_r_sha == hm_r_sha} dec=True"

    return {
        "id": cid,
        "group": group,
        "description": desc,
        "status": status,
        "reason": reason,
        "ed_extra": ed_extra,
        "hm_extra": hm_extra,
        "qp": qp,
        "dims": f"{w}x{h}x{frames}",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Run extended HM bit-exact parity matrix for edabk-hevc.")
    parser.add_argument("--encoder", default=str(EDABK_ROOT / "build/bin/EncApp"))
    parser.add_argument("--hm-encoder", default=find_default_hm_bin("TAppEncoder", "HM_ENCODER"))
    parser.add_argument("--hm-decoder", default=find_default_hm_bin("TAppDecoder", "HM_DECODER"))
    parser.add_argument("--cfg", default=str(EDABK_ROOT / "cfg/encoder_intra_main.cfg"))
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--json-out", default="")
    args = parser.parse_args()

    for label, p in (("encoder", args.encoder), ("hm-encoder", args.hm_encoder), ("hm-decoder", args.hm_decoder), ("cfg", args.cfg)):
        if not p or not os.path.isfile(p):
            print(f"ERROR: Missing {label}: {p}", file=sys.stderr)
            return 2

    with tempfile.TemporaryDirectory(prefix="edabk_hm_matrix_") as tmp_str:
        work = Path(tmp_str)
        fixtures = work / "fixtures"
        fixtures.mkdir()

        yuv_64 = fixtures / "mixed_64x64_1f.yuv"
        yuv_64.write_bytes(make_mixed_yuv(64, 64, 1, 13))
        yuv_62 = fixtures / "mixed_62x62_1f.yuv"
        yuv_62.write_bytes(make_mixed_yuv(62, 62, 1, 17))
        yuv_66 = fixtures / "mixed_66x66_1f.yuv"
        yuv_66.write_bytes(make_mixed_yuv(66, 66, 1, 19))
        yuv_130x98_3f = fixtures / "mixed_130x98_3f.yuv"
        yuv_130x98_3f.write_bytes(make_mixed_yuv(130, 98, 3, 23))
        yuv_64_3f = fixtures / "mixed_64x64_3f.yuv"
        yuv_64_3f.write_bytes(make_mixed_yuv(64, 64, 3, 31))
        yuv_16_17f = fixtures / "mixed_16x16_17f.yuv"
        yuv_16_17f.write_bytes(make_mixed_yuv(16, 16, 17, 43))
        yuv_256_2f = fixtures / "mixed_256x256_2f.yuv"
        yuv_256_2f.write_bytes(make_mixed_yuv(256, 256, 2, 53))
        yuv_64x192 = fixtures / "mixed_64x192_1f.yuv"
        yuv_64x192.write_bytes(make_mixed_yuv(64, 192, 1, 59))
        yuv_128x64 = fixtures / "mixed_128x64_1f.yuv"
        yuv_128x64.write_bytes(make_mixed_yuv(128, 64, 1, 61))
        yuv_512x256_2f = fixtures / "mixed_512x256_2f.yuv"
        yuv_512x256_2f.write_bytes(make_mixed_yuv(512, 256, 2, 67))
        yuv_576x192 = fixtures / "mixed_576x192_1f.yuv"
        yuv_576x192.write_bytes(make_mixed_yuv(576, 192, 1, 71))
        yuv_514x258 = fixtures / "mixed_514x258_1f.yuv"
        yuv_514x258.write_bytes(make_mixed_yuv(514, 258, 1, 73))

        cases = []

        # 1. QP sweep (52)
        for qp in range(52):
            cases.append((f"P3-QP-{qp:02d}", "QP_SWEEP", f"QP={qp} on 64x64", yuv_64, 64, 64, 1, qp, [], [], False))

        # 2. CU/TU matrix (56) — explicitly clamp QuadtreeTUMaxDepthInter to valid bound
        cu_tu_idx = 0
        for d in (1, 2, 3, 4):
            log2_min_cu = 6 - (d - 1)
            for tu_min in range(2, min(6, log2_min_cu)):
                max_bound = (6 - tu_min) + 1
                tu_max_choices = sorted({tu_min, 5})
                for tu_max in tu_max_choices:
                    tu_depth_choices = sorted({1, (1 + max_bound) // 2, max_bound})
                    for tu_depth in tu_depth_choices:
                        cu_tu_idx += 1
                        inter_depth = min(3, max_bound)
                        extra = [
                            f"--MaxPartitionDepth={d}",
                            f"--QuadtreeTULog2MinSize={tu_min}",
                            f"--QuadtreeTULog2MaxSize={tu_max}",
                            f"--QuadtreeTUMaxDepthIntra={tu_depth}",
                            f"--QuadtreeTUMaxDepthInter={inter_depth}",
                        ]
                        cases.append((
                            f"P3-CUTU-{cu_tu_idx:03d}",
                            "CU_TU_MATRIX",
                            f"D={d} TU=[2^{tu_min}..2^{tu_max}] DepthIntra={tu_depth} DepthInter={inter_depth}",
                            yuv_64, 64, 64, 1, 27, extra, extra, False,
                        ))

        # 3. Pruned 8-flag coding tool Cartesian product (96)
        flag_idx = 0
        for rdoq in (0, 1):
            for ts in (0, 1):
                ts_fast_vals = (0, 1) if ts == 1 else (0,)
                rdoq_ts_vals = (0, 1) if (ts == 1 and rdoq == 1) else (0,)
                for ts_fast in ts_fast_vals:
                    for rdoq_ts in rdoq_ts_vals:
                        for sign_hide in (0, 1):
                            for sao in (0, 1):
                                sao_lcu_vals = (0, 1) if sao == 1 else (0,)
                                for sao_lcu in sao_lcu_vals:
                                    for deblock in (0, 1):
                                        flag_idx += 1
                                        lf_disable = 1 - deblock
                                        extra = [
                                            f"--RDOQ={rdoq}",
                                            f"--RDOQTS={rdoq_ts}",
                                            f"--TransformSkip={ts}",
                                            f"--TransformSkipFast={ts_fast}",
                                            f"--SignHideFlag={sign_hide}",
                                            f"--SAO={sao}",
                                            f"--SAOLcuBoundary={sao_lcu}",
                                            f"--LoopFilterDisable={lf_disable}",
                                        ]
                                        cases.append((
                                            f"P3-FLAG-{flag_idx:03d}",
                                            "TOOL_FLAGS_96",
                                            f"RDOQ={rdoq} RDOQTS={rdoq_ts} TS={ts} TSF={ts_fast} SH={sign_hide} SAO={sao} SAOLCU={sao_lcu} DBF={deblock}",
                                            yuv_64, 64, 64, 1, 27, extra, extra, False,
                                        ))

        # 4. Edge & stress parity cases (15)
        edge_specs = [
            ("P3-EDGE-01", "62x62 ConfWin=1", yuv_62, 62, 62, 1, 27, ["--ConformanceWindowMode=1"], ["--ConformanceWindowMode=1"], False),
            ("P3-EDGE-02", "66x66 ConfWin=1", yuv_66, 66, 66, 1, 32, ["--ConformanceWindowMode=1"], ["--ConformanceWindowMode=1"], False),
            ("P3-EDGE-03", "130x98 3f ConfWin=1", yuv_130x98_3f, 130, 98, 3, 27, ["--ConformanceWindowMode=1"], ["--ConformanceWindowMode=1"], False),
            ("P3-EDGE-04", "DecodingRefreshType=0 3f", yuv_64_3f, 64, 64, 3, 27, ["-dr", "0"], ["-dr", "0"], False),
            ("P3-EDGE-05", "DecodingRefreshType=1 3f", yuv_64_3f, 64, 64, 3, 27, ["-dr", "1"], ["-dr", "1"], False),
            ("P3-EDGE-06", "DecodingRefreshType=2 w/ IntraPeriod=1 (HM rejects IDR on IntraPeriod=1)", yuv_64_3f, 64, 64, 3, 27, ["-dr", "2"], ["-dr", "2"], True),
            ("P3-EDGE-07", "ReWriteParamSetsFlag=0 3f", yuv_64_3f, 64, 64, 3, 27, ["--ReWriteParamSetsFlag=0"], ["--ReWriteParamSetsFlag=0"], False),
            ("P3-EDGE-08", "StrongIntraSmoothing=0", yuv_64, 64, 64, 1, 27, ["--StrongIntraSmoothing=0"], ["--StrongIntraSmoothing=0"], False),
            ("P3-EDGE-09", "LoopFilterOffsetInPPS=0 + offsets +6/-6", yuv_64, 64, 64, 1, 27, ["--LoopFilterOffsetInPPS=0", "--LoopFilterBetaOffset_div2=6", "--LoopFilterTcOffset_div2=-6"], ["--LoopFilterOffsetInPPS=0", "--LoopFilterBetaOffset_div2=6", "--LoopFilterTcOffset_div2=-6"], False),
            ("P3-EDGE-10", "LoopFilterBeta=-6 Tc=+6", yuv_64, 64, 64, 1, 27, ["--LoopFilterBetaOffset_div2=-6", "--LoopFilterTcOffset_div2=6"], ["--LoopFilterBetaOffset_div2=-6", "--LoopFilterTcOffset_div2=6"], False),
            ("P3-EDGE-11", "TestSAODisableAtPictureLevel=1 3f", yuv_64_3f, 64, 64, 3, 37, ["--TestSAODisableAtPictureLevel=1"], ["--TestSAODisableAtPictureLevel=1"], False),
            ("P3-EDGE-12", "FastUDIUseMPMEnabled=0", yuv_64, 64, 64, 1, 27, ["--FastUDIUseMPMEnabled=0"], ["--FastUDIUseMPMEnabled=0"], False),
            ("P3-EDGE-13", "CabacZeroWordPadding=0 (HM: --CabacZeroWordPaddingEnabled=0)", yuv_64, 64, 64, 1, 22, ["--CabacZeroWordPadding=0"], ["--CabacZeroWordPaddingEnabled=0"], False),
            ("P3-EDGE-14", "17-frame 16x16 POC progression DR=0", yuv_16_17f, 16, 16, 17, 27, ["--ConformanceWindowMode=1", "-dr", "0"], ["--ConformanceWindowMode=1", "-dr", "0"], False),
            ("P3-EDGE-15", "MaxPartitionDepth=3 + TS + SAO on 66x66", yuv_66, 66, 66, 1, 27, ["--ConformanceWindowMode=1", "--MaxPartitionDepth=3", "--TransformSkip=1", "--SAO=1"], ["--ConformanceWindowMode=1", "--MaxPartitionDepth=3", "--TransformSkip=1", "--SAO=1"], False),
        ]
        for cid, desc, yp, w, h, fr, qp, ed_ex, hm_ex, exp_hm_rej in edge_specs:
            cases.append((cid, "EDGE_STRESS", desc, yp, w, h, fr, qp, ed_ex, hm_ex, exp_hm_rej))

        # A second frame exercises the non-IDR slice flag in addition to the SPS.
        for mode in (0, 1, 2):
            flags = [f"--TMVPMode={mode}"]
            cases.append((f"P3-TMVP-{mode}", "EDGE_STRESS", flags[0], yuv_64_3f, 64, 64, 2, 32,
                          flags, flags, False))

        # 5. Tiles, WPP & Multi-Slice parity cases (16)
        tile_wpp_slice_specs = [
            ("P4-TWS-01", "512x256 2x1 uniform tiles LFCrossTile=1", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--LFCrossTileBoundaryFlag=1"]),
            ("P4-TWS-02", "512x256 2x1 uniform tiles LFCrossTile=0", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--LFCrossTileBoundaryFlag=0"]),
            ("P4-TWS-03", "512x256 1x2 uniform tiles LFCrossTile=1", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=1"]),
            ("P4-TWS-04", "512x256 1x2 uniform tiles LFCrossTile=0", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=0"]),
            ("P4-TWS-05", "512x256 2x2 uniform tiles 2f LFCrossTile=1", yuv_512x256_2f, 512, 256, 2, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=1"]),
            ("P4-TWS-06", "512x256 2x2 uniform tiles 2f LFCrossTile=0", yuv_512x256_2f, 512, 256, 2, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=0"]),
            ("P4-TWS-07", "576x192 non-uniform 2x2 tiles", yuv_576x192, 576, 192, 1, 27, ["--TileUniformSpacing=0", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--TileColumnWidthArray=4", "--TileRowHeightArray=1"]),
            ("P4-TWS-08", "256x256 WPP enabled 2f", yuv_256_2f, 256, 256, 2, 27, ["--WaveFrontSynchro=1"]),
            ("P4-TWS-09", "64x192 WPP 1-CTU-wide", yuv_64x192, 64, 192, 1, 27, ["--WaveFrontSynchro=1"]),
            ("P4-TWS-10", "128x64 WPP 1-CTU-high", yuv_128x64, 128, 64, 1, 27, ["--WaveFrontSynchro=1"]),
            ("P4-TWS-11", "256x256 SliceMode=1 Arg=5 LFCrossSlice=1", yuv_256_2f, 256, 256, 1, 27, ["--SliceMode=1", "--SliceArgument=5", "--LFCrossSliceBoundaryFlag=1"]),
            ("P4-TWS-12", "256x256 SliceMode=1 Arg=5 LFCrossSlice=0", yuv_256_2f, 256, 256, 1, 27, ["--SliceMode=1", "--SliceArgument=5", "--LFCrossSliceBoundaryFlag=0"]),
            ("P4-TWS-13", "256x256 SliceMode=1 Arg=5 + WPP", yuv_256_2f, 256, 256, 1, 27, ["--SliceMode=1", "--SliceArgument=5", "--WaveFrontSynchro=1"]),
            ("P4-TWS-14", "512x256 2x2 tiles + SliceMode=1 Arg=5", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=1", "--SliceArgument=5"]),
            ("P4-TWS-15", "512x256 2x2 tiles + SliceMode=3 Arg=1 LFCross=0", yuv_512x256_2f, 512, 256, 1, 27, ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=3", "--SliceArgument=1", "--LFCrossTileBoundaryFlag=0", "--LFCrossSliceBoundaryFlag=0"]),
            ("P4-TWS-16", "514x258 ConfWin=1 2x2 tiles", yuv_514x258, 514, 258, 1, 27, ["--ConformanceWindowMode=1", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1"]),
        ]
        for cid, desc, yp, w, h, fr, qp, ex in tile_wpp_slice_specs:
            cases.append((cid, "TILES_WPP_SLICE", desc, yp, w, h, fr, qp, ex, ex, False))

        results = []
        with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futs = [pool.submit(run_parity_case, sp, work, args.encoder, args.hm_encoder, args.hm_decoder, args.cfg) for sp in cases]
            for fut in as_completed(futs):
                results.append(fut.result())

        results.sort(key=lambda r: r["id"])
        counts = {}
        by_group = {}
        for r in results:
            st = r["status"]
            g = r["group"]
            counts[st] = counts.get(st, 0) + 1
            by_group.setdefault(g, {})
            by_group[g][st] = by_group[g].get(st, 0) + 1

        if args.json_out:
            Path(args.json_out).write_text(json.dumps({"total": len(results), "counts": counts, "by_group": by_group, "results": results}, indent=2), encoding="utf-8")

        print(f"HM Matrix Parity: {len(results)} cases | counts: {counts}")
        for g, cg in sorted(by_group.items()):
            print(f"  {g:15s}: {cg}")

        non_pass = [r for r in results if r["status"] != "PASS"]
        if non_pass:
            print("\nNON-PASS NOTES:")
            for r in non_pass:
                print(f"  [{r['id']}] {r['status']}: {r['description']} -> {r['reason']}")

        failures = [r for r in results if r["status"] == "FAIL"]
        return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
