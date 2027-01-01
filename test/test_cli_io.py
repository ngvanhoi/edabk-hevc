#!/usr/bin/env python3
"""
Exhaustive CLI & I/O Regression Suite for edabk-hevc.

Covers:
  - BASE: path aliasing (direct/symlink/hardlink), /dev/full, odd 4:2:0 dims, valid controls
  - CLI: help, missing values, unknown flags, syntax/types, int wraparound, nan/inf doubles
  - CFG: .cfg parsing, malformed lines, directory rejection, duplicate keys, precedence, out-of-scope rejection
  - VAL: domain bounds, interdependent CU/TU geometry, FrameRate, DBF offsets, SAO rates, Level, TMVPMode, overflow
  - IO: missing/empty/truncated YUV, FrameSkip, output preservation, read-only output, /dev/full, aliases
  - DIM: 4:2:0 even/padding/CTU/MinCU boundary dimensions
  - MODE: --mode=exact|fast validation and TAppDecoder bit-exact recon check
  - TILE: Tiles (uniform/non-uniform), WPP, Multi-Slice (Exact & Fast + HM decode) & invalid combos
  - FAST: --mode=fast multi-level SIZE_NxN RQT matrix, tool flags, QP extremes, multi-frame reuse
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from hm_utils import EDABK_ROOT, find_default_hm_decoder


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_yuv_bytes(width: int, height: int, frames: int, seed: int = 17) -> bytes:
    out = bytearray()
    cw = width // 2
    ch = height // 2
    for f in range(frames):
        base = (seed + f * 41) & 0xFF
        for y in range(height):
            for x in range(width):
                val = (base + ((x * 5 + y * 3) & 0x3F) + (((x // 8) ^ (y // 8)) * 13)) & 0xFF
                out.append(val)
        for y in range(ch):
            for x in range(cw):
                out.append((96 + f * 23 + x * 3 + y * 2) & 0xFF)
        for y in range(ch):
            for x in range(cw):
                out.append((144 - f * 19 + x * 2 + y * 5) & 0xFF)
    return bytes(out)


def run_cmd(args, cwd: Path):
    proc = subprocess.run(
        [str(x) for x in args],
        cwd=str(cwd),
        capture_output=True,
        text=True,
        timeout=60,
    )
    return proc.returncode, proc.stdout, proc.stderr


def has_meaningful_error(stderr: str) -> bool:
    s = stderr.strip()
    if not s or s == "Error:":
        return False
    if s.startswith("Error:"):
        return len(s[len("Error:"):].strip()) > 0
    return True


def verify_hm_decode(hm_dec: str, case_dir: Path, bs_path: Path, recon_path: Path):
    if not hm_dec:
        return True, "HM decode skipped (decoder not configured)", True
    dec_yuv = case_dir / "hm_dec.yuv"
    rc, out, err = run_cmd([hm_dec, "-b", bs_path, "-o", dec_yuv], cwd=case_dir)
    if rc != 0:
        return False, f"TAppDecoder rc={rc}: {err.strip() or out.strip()}", False
    if not dec_yuv.exists() or not recon_path.exists():
        return False, "Missing decoded or recon YUV", False
    rec_bytes = recon_path.read_bytes()
    dec_bytes = dec_yuv.read_bytes()
    if rec_bytes != dec_bytes:
        return False, f"Recon/Dec mismatch: rec={len(rec_bytes)}B dec={len(dec_bytes)}B", False
    return True, f"HM decode exact ({len(rec_bytes)}B)", False


def main() -> int:
    parser = argparse.ArgumentParser(description="Run CLI & I/O regression suite for edabk-hevc.")
    parser.add_argument("--encoder", default=str(EDABK_ROOT / "build/bin/EncApp"))
    parser.add_argument("--hm-decoder", default=find_default_hm_decoder())
    parser.add_argument("--no-hm-decoder", action="store_true", help="Skip external HM decoder verification")
    parser.add_argument("--require-hm-decoder", action="store_true", help="Fail if external HM decoder is unavailable")
    parser.add_argument("--json-out", default="", help="Optional path to write JSON results")
    parser.add_argument("--rmd-recon-ref", action="store_true", help="Use reconstructed-edge Fast reference vectors")
    args = parser.parse_args()

    enc_path = Path(args.encoder).resolve()
    if not enc_path.is_file():
        print(f"ERROR: EncApp not found at {enc_path}", file=sys.stderr)
        return 2

    hm_dec = "" if args.no_hm_decoder else args.hm_decoder
    if args.require_hm_decoder and not hm_dec:
        print("ERROR: HM decoder is required (--require-hm-decoder) but not configured or --no-hm-decoder was set", file=sys.stderr)
        return 2
    if hm_dec and not os.path.isfile(hm_dec):
        print(f"ERROR: HM decoder not found at {hm_dec}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="edabk_cli_io_") as tmp_str:
        work = Path(tmp_str)
        fixtures_dir = work / "fixtures"
        fixtures_dir.mkdir()

        yuv_64_1f = fixtures_dir / "in_64x64_1f.yuv"
        yuv_64_1f.write_bytes(make_yuv_bytes(64, 64, 1, 11))

        yuv_64_2f = fixtures_dir / "in_64x64_2f.yuv"
        yuv_64_2f.write_bytes(make_yuv_bytes(64, 64, 2, 29))

        yuv_66_1f = fixtures_dir / "in_66x66_1f.yuv"
        yuv_66_1f.write_bytes(make_yuv_bytes(66, 66, 1, 37))

        yuv_odd_65x64 = fixtures_dir / "in_65x64_1f.yuv"
        yuv_odd_65x64.write_bytes(b"\x80" * 16384)

        cfg_base = fixtures_dir / "base.cfg"
        cfg_base.write_text(
            "# Base test config\n"
            "Profile : main\n"
            "QP : 32\n"
            "FramesToBeEncoded = 1\n"
            "IntraPeriod : 1\n"
            "GOPSize : 1\n"
            "MaxCUWidth : 64\n"
            "MaxCUHeight : 64\n"
            "MaxPartitionDepth : 4\n"
            "QuadtreeTULog2MaxSize : 5\n"
            "QuadtreeTULog2MinSize : 2\n"
            "QuadtreeTUMaxDepthIntra : 3\n"
            "QuadtreeTUMaxDepthInter : 3\n",
            encoding="utf-8",
        )

        results = []
        skipped_hm = 0

        def add_result(case_id, group, desc, passed, expected, actual, cmd=None):
            results.append(
                {
                    "id": case_id,
                    "group": group,
                    "description": desc,
                    "passed": bool(passed),
                    "expected": expected,
                    "actual": actual,
                    "cmd": [str(c) for c in cmd] if cmd else [],
                }
            )

        def make_case_dir(case_id: str) -> Path:
            d = work / case_id
            d.mkdir(parents=True, exist_ok=True)
            return d

        def run_std_case(
            case_id,
            group,
            desc,
            extra_args,
            expect_rc_zero=True,
            w=64,
            h=64,
            frames=1,
            qp=32,
            in_file=None,
            use_cfg=True,
            with_recon=True,
            verify_hm=False,
            check_diag=True,
            pre_files=None,
            check_pre_preserved=False,
            custom_b=None,
            custom_o=None,
            omit_i=False,
            expect_err_substr="",
        ):
            nonlocal skipped_hm
            d = make_case_dir(case_id)
            if in_file is None:
                in_file = d / "in.yuv"
                in_file.write_bytes(make_yuv_bytes(w, h, frames, 17))
            bs_file = Path(custom_b) if custom_b is not None else (d / "str.bin")
            rec_file = Path(custom_o) if custom_o is not None else (d / "rec.yuv")

            pre_hashes = {}
            if pre_files:
                for p, content in pre_files.items():
                    pp = Path(p)
                    pp.write_bytes(content)
                    pre_hashes[str(pp)] = (len(content), sha256_bytes(content))

            cmd = [enc_path]
            if use_cfg:
                cmd += ["-c", cfg_base]
            if not omit_i:
                cmd += ["-i", in_file]
            cmd += ["-wdt", str(w), "-hgt", str(h), "-fr", "30", "-f", str(frames), "-q", str(qp), "-b", bs_file]
            if with_recon:
                cmd += ["-o", rec_file]
            cmd += list(extra_args)

            rc, out, err = run_cmd(cmd, cwd=d)

            ok = True
            reasons = []
            if expect_rc_zero:
                if rc != 0:
                    ok = False
                    reasons.append(f"rc={rc}, stderr={err.strip()!r}")
                else:
                    if not bs_file.exists() or bs_file.stat().st_size == 0:
                        ok = False
                        reasons.append("empty/missing bitstream")
                    if with_recon:
                        expected_bytes = frames * (w * h + 2 * (w // 2) * (h // 2))
                        if not rec_file.exists() or rec_file.stat().st_size != expected_bytes:
                            actual_sz = rec_file.stat().st_size if rec_file.exists() else -1
                            ok = False
                            reasons.append(f"recon size={actual_sz} expected={expected_bytes}")
                    if verify_hm:
                        if with_recon:
                            hm_ok, hm_msg, hm_was_skipped = verify_hm_decode(hm_dec, d, bs_file, rec_file)
                        elif hm_dec:
                            dec_yuv = d / "hm_dec_only.yuv"
                            drc, _, _ = run_cmd([hm_dec, "-b", bs_file, "-o", dec_yuv], cwd=d)
                            hm_ok = drc == 0 and dec_yuv.exists() and dec_yuv.stat().st_size > 0
                            hm_msg = f"HM decode rc={drc}, size={dec_yuv.stat().st_size if dec_yuv.exists() else 0}"
                            hm_was_skipped = False
                        else:
                            hm_ok, hm_msg, hm_was_skipped = True, "HM decode skipped", True
                        if hm_was_skipped:
                            skipped_hm += 1
                        if not hm_ok:
                            ok = False
                        reasons.append(hm_msg)
            else:
                if rc == 0:
                    ok = False
                    reasons.append("unexpected rc=0 (accepted)")
                elif rc < 0 or rc >= 128:
                    ok = False
                    reasons.append(f"process terminated abnormally (rc={rc})")
                if check_diag and not has_meaningful_error(err):
                    ok = False
                    reasons.append(f"blank or missing stderr diagnostic ({err.strip()!r})")
                if expect_err_substr and expect_err_substr.lower() not in err.lower():
                    ok = False
                    reasons.append(f"stderr missing expected substring {expect_err_substr!r} (got {err.strip()!r})")

            if check_pre_preserved and pre_hashes:
                for p_str, (orig_len, orig_hash) in pre_hashes.items():
                    pp = Path(p_str)
                    if not pp.exists():
                        ok = False
                        reasons.append(f"pre-existing file deleted: {p_str}")
                    else:
                        cur = pp.read_bytes()
                        if len(cur) != orig_len or sha256_bytes(cur) != orig_hash:
                            ok = False
                            reasons.append(f"pre-existing file modified: {p_str} ({orig_len}B -> {len(cur)}B)")

            expected_str = "rc==0" + (" & HM exact" if (verify_hm and hm_dec) else "") if expect_rc_zero else "rc!=0 + diagnostic"
            if reasons:
                actual_str = f"rc={rc}; " + "; ".join(reasons)
            else:
                last_out = out.strip().splitlines()[-1] if out.strip() else ""
                actual_str = f"rc={rc}; stderr={err.strip()!r}; out_tail={last_out!r}"
            add_result(case_id, group, desc, ok, expected_str, actual_str, cmd=cmd)
            return d, rc, out, err

        # 1. BASE (11)
        data_64 = yuv_64_1f.read_bytes()
        d = make_case_dir("BASE-01")
        in_01 = d / "in.yuv"
        run_std_case("BASE-01", "BASE", "Path alias -b == -i preserves input", [], expect_rc_zero=False, in_file=in_01, custom_b=in_01, pre_files={in_01: data_64}, check_pre_preserved=True)

        d = make_case_dir("BASE-02")
        in_02 = d / "in.yuv"
        run_std_case("BASE-02", "BASE", "Path alias -o == -i preserves input", [], expect_rc_zero=False, in_file=in_02, custom_o=in_02, pre_files={in_02: data_64}, check_pre_preserved=True)

        d = make_case_dir("BASE-03")
        in_03 = d / "in.yuv"
        in_03.write_bytes(data_64)
        sym_03 = d / "sym_bs.bin"
        sym_03.symlink_to(in_03)
        run_std_case("BASE-03", "BASE", "Path alias -b == symlink(-i) preserves input", [], expect_rc_zero=False, in_file=in_03, custom_b=sym_03, pre_files={in_03: data_64}, check_pre_preserved=True)

        d = make_case_dir("BASE-04")
        in_04 = d / "in.yuv"
        in_04.write_bytes(data_64)
        hl_04 = d / "hl_rec.yuv"
        os.link(in_04, hl_04)
        run_std_case("BASE-04", "BASE", "Path alias -o == hardlink(-i) preserves input", [], expect_rc_zero=False, in_file=in_04, custom_o=hl_04, pre_files={in_04: data_64}, check_pre_preserved=True)

        d = make_case_dir("BASE-05")
        shared_bo = d / "shared_out.dat"
        run_std_case("BASE-05", "BASE", "Path alias -b == -o rejects and preserves existing file", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_b=shared_bo, custom_o=shared_bo, pre_files={shared_bo: b"KEEP_ME_SENTINEL"}, check_pre_preserved=True)

        for case_id, reverse in (("BASE-12", False), ("BASE-13", True)):
            target = make_case_dir(case_id) / "new-output"
            run_std_case(case_id, "BASE", "Relative and absolute paths to the same new output",
                         ["--mode=fast"], expect_rc_zero=False, expect_err_substr="must be distinct",
                         custom_b=target if reverse else target.name, custom_o=target.name if reverse else target)
            add_result(case_id + "-absent", "BASE", "No output created on alias", not target.exists(),
                       "absent", "created" if target.exists() else "absent")

        target = make_case_dir("BASE-14") / "new-output"
        link = target.with_name("link")
        link.symlink_to(target.name)
        run_std_case("BASE-14", "BASE", "Dangling output link aliases a new file", [],
                     expect_rc_zero=False, custom_b=target, custom_o=link)
        add_result("BASE-14-absent", "BASE", "No output created on alias", not target.exists(),
                   "absent", "created" if target.exists() else "absent")

        if Path("/dev/full").exists():
            run_std_case("BASE-06", "BASE", "Bitstream write failure to /dev/full returns rc!=0", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_b="/dev/full")
        else:
            add_result("BASE-06", "BASE", "/dev/full unavailable on platform", True, "skip", "skipped")

        run_std_case("BASE-07", "BASE", "Odd width 65x64 rejected with ConformanceWindowMode=1", ["--ConformanceWindowMode=1"], expect_rc_zero=False, w=65, h=64, in_file=yuv_odd_65x64)
        run_std_case("BASE-08", "BASE", "Odd height 64x65 rejected with ConformanceWindowMode=1", ["--ConformanceWindowMode=1"], expect_rc_zero=False, w=64, h=65, in_file=yuv_odd_65x64)
        run_std_case("BASE-09", "BASE", "Odd width+height 65x65 rejected with ConformanceWindowMode=1", ["--ConformanceWindowMode=1"], expect_rc_zero=False, w=65, h=65, in_file=yuv_odd_65x64)
        run_std_case("BASE-10", "BASE", "Control 64x64 encodes and HM decodes byte-exact", [], expect_rc_zero=True, w=64, h=64, in_file=yuv_64_1f, verify_hm=True)
        run_std_case("BASE-11", "BASE", "Control 66x66 w/ ConformanceWindowMode=1 encodes and HM decodes byte-exact", ["--ConformanceWindowMode=1"], expect_rc_zero=True, w=66, h=66, in_file=yuv_66_1f, verify_hm=True)

        # 2. CLI (36)
        for idx, hflag in enumerate(["-h", "--help"], start=1):
            d = make_case_dir(f"CLI-0{idx}")
            cmd = [enc_path, hflag]
            rc, out, _ = run_cmd(cmd, cwd=d)
            add_result(f"CLI-0{idx}", "CLI", f"Help flag {hflag}", rc == 0 and "Usage:" in out, "rc==0 & Usage", f"rc={rc}", cmd)

        missing_flags = ["-c", "-i", "-b", "-o", "-wdt", "-hgt", "-fr", "-fs", "-f", "-q", "-ip", "-dr", "-g", "--QP"]
        for idx, fl in enumerate(missing_flags, start=3):
            d = make_case_dir(f"CLI-{idx:02d}")
            cmd = [enc_path, fl]
            rc, _, err = run_cmd(cmd, cwd=d)
            add_result(f"CLI-{idx:02d}", "CLI", f"Missing value after {fl}", rc != 0 and has_meaningful_error(err), "rc!=0 + diag", f"rc={rc}; err={err.strip()!r}", cmd)

        for cid, desc, extra in [
            ("CLI-17", "Positional unexpected token", ["unexpected_arg"]),
            ("CLI-18", "Unknown short flag -z", ["-z"]),
            ("CLI-19", "Unknown long flag --UnknownKey=1", ["--UnknownKey=1"]),
            ("CLI-20", "Unknown long flag --UnknownKey 1", ["--UnknownKey", "1"]),
        ]:
            run_std_case(cid, "CLI", desc, extra, expect_rc_zero=False, in_file=yuv_64_1f)

        run_std_case("CLI-21", "CLI", "Long --Key=Val and case-insensitive --qp=27", ["--qp=27"], expect_rc_zero=True, in_file=yuv_64_1f, verify_hm=True)
        run_std_case("CLI-22", "CLI", "Long '--QP 27' two-token form", ["--QP", "27"], expect_rc_zero=True, in_file=yuv_64_1f, verify_hm=True)
        run_std_case("CLI-23", "CLI", "Bool spellings true/false/yes/no/on/off", ["--SAO=true", "--RDOQ=yes", "--SignHideFlag=on", "--LoopFilterDisable=false", "--TransformSkip=no", "--StrongIntraSmoothing=off"], expect_rc_zero=True, in_file=yuv_64_1f, verify_hm=True)

        for cid, desc, extra in [
            ("CLI-24", "Invalid bool --SAO=maybe", ["--SAO=maybe"]),
            ("CLI-25", "Invalid int --QP=abc", ["--QP=abc"]),
            ("CLI-26", "Trailing garbage int --QP=12abc", ["--QP=12abc"]),
            ("CLI-27", "Empty int value --QP=", ["--QP="]),
            ("CLI-28", "Invalid double --SAOEncodingRate=abc", ["--SAOEncodingRate=abc"]),
            ("CLI-29", "Short flag invalid int -q abc has diagnostic", ["-q", "abc"]),
            ("CLI-30", "Short flag invalid int -wdt xyz has diagnostic", ["-wdt", "xyz"]),
        ]:
            run_std_case(cid, "CLI", desc, extra, expect_rc_zero=False, in_file=yuv_64_1f, check_diag=True)

        run_std_case("CLI-31", "CLI", "32-bit wrap int overflow -q 4294967328", ["-q", "4294967328"], expect_rc_zero=False, in_file=yuv_64_1f)
        run_std_case("CLI-32", "CLI", "32-bit wrap int overflow -wdt 4294967360", [], expect_rc_zero=False, w=4294967360, h=64, in_file=yuv_64_1f)
        run_std_case("CLI-33", "CLI", "64-bit strtol ERANGE overflow -q 99999999999999999999", ["-q", "99999999999999999999"], expect_rc_zero=False, in_file=yuv_64_1f)
        run_std_case("CLI-34", "CLI", "Negative UInt option --MaxCUWidth=-64", ["--MaxCUWidth=-64"], expect_rc_zero=False, in_file=yuv_64_1f)
        run_std_case("CLI-35", "CLI", "Non-finite double --SAOEncodingRate=nan", ["--SAOEncodingRate=nan"], expect_rc_zero=False, in_file=yuv_64_1f)
        run_std_case("CLI-36", "CLI", "Non-finite double --SAOEncodingRate=inf", ["--SAOEncodingRate=inf"], expect_rc_zero=False, in_file=yuv_64_1f)

        # 3. CFG (16)
        d = make_case_dir("CFG-01")
        run_std_case("CFG-01", "CFG", "Missing config file path", ["-c", d / "no_such.cfg"], expect_rc_zero=False, in_file=yuv_64_1f, use_cfg=False, expect_err_substr="cannot open config")

        d = make_case_dir("CFG-02")
        bad_cfg = d / "bad_line.cfg"
        bad_cfg.write_text(cfg_base.read_text() + "THIS_LINE_HAS_NO_SEPARATOR\n", encoding="utf-8")
        run_std_case("CFG-02", "CFG", "Config line without ':' or '=' rejected", ["-c", bad_cfg], expect_rc_zero=False, in_file=yuv_64_1f, use_cfg=False, expect_err_substr="malformed config")

        d20 = make_case_dir("CFG-20")
        cfg_dir = d20 / "as_dir"
        cfg_dir.mkdir()
        run_std_case("CFG-20", "CFG", "Config path as existing directory rejected", ["-c", cfg_dir], expect_rc_zero=False, in_file=yuv_64_1f, use_cfg=False, expect_err_substr="directory")

        d = make_case_dir("CFG-03")
        dup_cfg = d / "dup.cfg"
        dup_cfg.write_text(cfg_base.read_text() + "QP : 22 # first\nQP = 40 # second wins\n", encoding="utf-8")
        run_std_case("CFG-03", "CFG", "Duplicate key in .cfg parses cleanly", ["-c", dup_cfg], expect_rc_zero=True, in_file=yuv_64_1f, use_cfg=False, qp=40)

        d3_b = make_case_dir("CFG-03b")
        cmd_3b = [enc_path, "-c", dup_cfg, "-i", yuv_64_1f, "-wdt", "64", "-hgt", "64", "-fr", "30", "-f", "1", "-b", d3_b / "str.bin"]
        rc_3b, out_3b, _ = run_cmd(cmd_3b, cwd=d3_b)
        add_result("CFG-03b", "CFG", "Duplicate key in .cfg applies last (QP 40)", rc_3b == 0 and "QP 40" in out_3b, "QP 40 in stdout", f"rc={rc_3b}", cmd_3b)

        d4 = make_case_dir("CFG-04")
        cmd_4a = [enc_path, "-c", cfg_base, "-q", "22", "-i", yuv_64_1f, "-wdt", "64", "-hgt", "64", "-fr", "30", "-f", "1", "-b", d4 / "a.bin"]
        rc_4a, out_4a, _ = run_cmd(cmd_4a, cwd=d4)
        cmd_4b = [enc_path, "-q", "22", "-c", cfg_base, "-i", yuv_64_1f, "-wdt", "64", "-hgt", "64", "-fr", "30", "-f", "1", "-b", d4 / "b.bin"]
        rc_4b, out_4b, _ = run_cmd(cmd_4b, cwd=d4)
        add_result("CFG-04", "CFG", "Precedence order: later option (.cfg or CLI) overrides earlier", rc_4a == 0 and "QP 22" in out_4a and rc_4b == 0 and "QP 32" in out_4b, "QP 22 then QP 32", f"rc=({rc_4a},{rc_4b})", cmd_4b)

        oos_int_keys = ["MaxDeltaQP", "MaxCuDQPDepth", "DeltaQpRD", "DeblockingFilterMetric", "ScalingList"]
        for idx, k in enumerate(oos_int_keys, start=5):
            run_std_case(f"CFG-{idx:02d}", "CFG", f"Out-of-scope int option {k}=1 rejected", [f"--{k}=1"], expect_rc_zero=False, in_file=yuv_64_1f)

        oos_bool_keys = ["PCMEnabledFlag", "TransquantBypassEnable", "CUTransquantBypassFlagForce"]
        for idx, k in enumerate(oos_bool_keys, start=10):
            run_std_case(f"CFG-{idx:02d}", "CFG", f"Out-of-scope bool option {k}=1 rejected", [f"--{k}=1"], expect_rc_zero=False, in_file=yuv_64_1f)

        run_std_case(
            "CFG-18", "CFG", "Harmless Inter + disabled out-of-scope companion keys accepted",
            [
                "--FastSearch=1", "--SearchRange=64", "--HadamardME=1", "--FEN=1", "--FDM=1", "--LastValidFrame=0",
                "--MaxDeltaQP=0", "--SliceMode=0", "--NumTileColumnsMinus1=0", "--WaveFrontSynchro=0", "--ScalingList=0",
                "--PCMEnabledFlag=0", "--SliceArgument=1500", "--PCMLog2MaxSize=5", "--ScalingListFile=dummy.txt",
            ],
            expect_rc_zero=True, in_file=yuv_64_1f, verify_hm=True,
        )

        d19 = make_case_dir("CFG-19")
        cfg_with_io = d19 / "full.cfg"
        cfg_with_io.write_text(
            cfg_base.read_text() + f"InputFile : {yuv_64_1f}\nBitstreamFile : {d19 / 'out.bin'}\nReconFile : {d19 / 'out.yuv'}\nSourceWidth : 64\nSourceHeight : 64\nFrameRate : 30\n",
            encoding="utf-8",
        )
        cmd_19 = [enc_path, "-c", cfg_with_io]
        rc_19, _, err_19 = run_cmd(cmd_19, cwd=d19)
        if rc_19 == 0:
            hm_ok_19, hm_msg_19, hm_skip_19 = verify_hm_decode(hm_dec, d19, d19 / "out.bin", d19 / "out.yuv")
            if hm_skip_19:
                skipped_hm += 1
        else:
            hm_ok_19, hm_msg_19 = False, err_19.strip()
        add_result("CFG-19", "CFG", "All parameters provided inside .cfg without CLI flags", rc_19 == 0 and hm_ok_19, "rc==0 & HM exact", f"rc={rc_19}; {hm_msg_19}", cmd_19)

        # 4. VAL (42)
        val_cases = [
            ("VAL-01", "Missing -i / InputFile", dict(omit_i=True, expect_rc_zero=False)),
            ("VAL-02", "SourceWidth=0 rejected", dict(w=0, h=64, expect_rc_zero=False)),
            ("VAL-03", "SourceHeight=-64 rejected", dict(w=64, h=-64, expect_rc_zero=False)),
            ("VAL-04", "FramesToBeEncoded=0 rejected", dict(frames=0, expect_rc_zero=False)),
            ("VAL-05", "FramesToBeEncoded=-1 rejected", dict(frames=-1, expect_rc_zero=False)),
            ("VAL-06", "FrameSkip=-1 rejected", dict(extra=["-fs", "-1"], expect_rc_zero=False)),
            ("VAL-07", "QP=0 valid", dict(qp=0, expect_rc_zero=True, verify_hm=True)),
            ("VAL-08", "QP=51 valid", dict(qp=51, expect_rc_zero=True, verify_hm=True)),
            ("VAL-09", "QP=-1 rejected", dict(qp=-1, expect_rc_zero=False)),
            ("VAL-10", "QP=52 rejected", dict(qp=52, expect_rc_zero=False)),
            ("VAL-11", "DecodingRefreshType=0 valid", dict(extra=["-dr", "0"], expect_rc_zero=True, verify_hm=True)),
            ("VAL-12", "DecodingRefreshType=2 valid", dict(extra=["-dr", "2"], expect_rc_zero=True, verify_hm=True)),
            ("VAL-13", "DecodingRefreshType=3 rejected", dict(extra=["-dr", "3"], expect_rc_zero=False)),
            ("VAL-14", "ConformanceWindowMode=2 rejected", dict(extra=["--ConformanceWindowMode=2"], expect_rc_zero=False)),
            ("VAL-15", "Profile=main10 rejected", dict(extra=["--Profile=main10"], expect_rc_zero=False, expect_err_substr="Profile")),
            ("VAL-16", "InputBitDepth=10 rejected", dict(extra=["--InputBitDepth=10"], expect_rc_zero=False)),
            ("VAL-17", "InternalBitDepth=10 rejected", dict(extra=["--InternalBitDepth=10"], expect_rc_zero=False)),
            ("VAL-18", "InputChromaFormat=444 rejected", dict(extra=["--InputChromaFormat=444"], expect_rc_zero=False)),
            ("VAL-19", "ChromaFormatIDC=444 rejected", dict(extra=["--ChromaFormatIDC=444"], expect_rc_zero=False)),
            ("VAL-20", "GOPSize=2 rejected", dict(extra=["-g", "2"], expect_rc_zero=False, expect_err_substr="GOPSize")),
            ("VAL-21", "IntraPeriod=2 rejected", dict(extra=["-ip", "2"], expect_rc_zero=False)),
            ("VAL-22", "MaxCUWidth=32 rejected", dict(extra=["--MaxCUWidth=32"], expect_rc_zero=False)),
            ("VAL-23", "MaxCUHeight=32 rejected", dict(extra=["--MaxCUHeight=32"], expect_rc_zero=False)),
            ("VAL-24", "MaxPartitionDepth=0 rejected", dict(extra=["--MaxPartitionDepth=0"], expect_rc_zero=False)),
            ("VAL-25", "MaxPartitionDepth=5 rejected", dict(extra=["--MaxPartitionDepth=5"], expect_rc_zero=False)),
            ("VAL-26", "MaxPartitionDepth=1 valid w/ MinSize=2 Depth=1", dict(extra=["--MaxPartitionDepth=1", "--QuadtreeTULog2MinSize=2", "--QuadtreeTUMaxDepthIntra=1"], expect_rc_zero=True, verify_hm=True)),
            ("VAL-27", "QuadtreeTULog2MinSize=1 rejected", dict(extra=["--QuadtreeTULog2MinSize=1"], expect_rc_zero=False)),
            ("VAL-28", "QuadtreeTULog2MinSize=3 == log2(MinCU=8) rejected", dict(extra=["--MaxPartitionDepth=4", "--QuadtreeTULog2MinSize=3"], expect_rc_zero=False)),
            ("VAL-29", "QuadtreeTULog2MaxSize < MinSize rejected", dict(extra=["--QuadtreeTULog2MinSize=3", "--QuadtreeTULog2MaxSize=2", "--MaxPartitionDepth=3"], expect_rc_zero=False)),
            ("VAL-30", "QuadtreeTULog2MaxSize=6 rejected", dict(extra=["--QuadtreeTULog2MaxSize=6"], expect_rc_zero=False)),
            ("VAL-31", "QuadtreeTUMaxDepthIntra=0 rejected", dict(extra=["--QuadtreeTUMaxDepthIntra=0"], expect_rc_zero=False)),
            ("VAL-32", "QuadtreeTUMaxDepthIntra=6 > bound(5) rejected", dict(extra=["--QuadtreeTUMaxDepthIntra=6"], expect_rc_zero=False)),
            ("VAL-33", "TransformSkipLog2MaxSize=3 rejected", dict(extra=["--TransformSkipLog2MaxSize=3"], expect_rc_zero=False)),
            ("VAL-34", "FrameRate=0 rejected", dict(extra=["-fr", "0"], expect_rc_zero=False)),
            ("VAL-35", "FrameRate=-30 rejected", dict(extra=["-fr", "-30"], expect_rc_zero=False)),
            ("VAL-36", "LoopFilterBetaOffset_div2=7 rejected", dict(extra=["--LoopFilterBetaOffset_div2=7"], expect_rc_zero=False)),
            ("VAL-37", "LoopFilterTcOffset_div2=-7 rejected", dict(extra=["--LoopFilterTcOffset_div2=-7"], expect_rc_zero=False)),
            ("VAL-38", "MaxPartitionDepth=4 + TULog2Max=3 + TUMaxDepthIntra=5 valid", dict(extra=["--MaxPartitionDepth=4", "--QuadtreeTULog2MinSize=2", "--QuadtreeTULog2MaxSize=3", "--QuadtreeTUMaxDepthIntra=5"], expect_rc_zero=True, verify_hm=True)),
            ("VAL-39", "Negative SAOEncodingRate=-0.5 rejected", dict(extra=["--SAOEncodingRate=-0.5"], expect_rc_zero=False)),
            ("VAL-40", "Unsupported Level=garbage rejected", dict(extra=["--Level=garbage"], expect_rc_zero=False, expect_err_substr="Level")),
            ("VAL-41", "Out-of-range TMVPMode=9 rejected", dict(extra=["--TMVPMode=9"], expect_rc_zero=False, expect_err_substr="TMVPMode")),
            ("VAL-42", "ConformanceWindowMode=1 padding 32-bit overflow rejected cleanly", dict(w=2147483646, h=64, extra=["--ConformanceWindowMode=1"], expect_rc_zero=False, expect_err_substr="overflow")),
            ("VAL-43", "Oversized width 32768x64 with Level=none rejected cleanly", dict(w=32768, h=64, extra=["--Level=none"], expect_rc_zero=False, expect_err_substr="maximum supported size")),
            ("VAL-44", "Oversized 8192x8192 with Level=none rejected cleanly", dict(w=8192, h=8192, extra=["--Level=none"], expect_rc_zero=False, expect_err_substr="maximum supported size")),
        ]
        for cid, desc, kw in val_cases:
            extra = kw.pop("extra", [])
            run_std_case(cid, "VAL", desc, extra, in_file=yuv_64_1f, **kw)

        # 5. IO (18)
        d = make_case_dir("IO-01")
        run_std_case("IO-01", "IO", "Missing input preserves pre-existing -b and -o", [], expect_rc_zero=False, in_file=d / "missing.yuv", pre_files={d / "str.bin": b"KEEP_BS", d / "rec.yuv": b"KEEP_REC"}, check_pre_preserved=True)

        d = make_case_dir("IO-02")
        empty_yuv = d / "empty.yuv"
        empty_yuv.write_bytes(b"")
        run_std_case("IO-02", "IO", "Empty 0-byte input YUV rejected", [], expect_rc_zero=False, in_file=empty_yuv)

        d = make_case_dir("IO-03")
        no_v = d / "no_v.yuv"
        no_v.write_bytes(yuv_64_1f.read_bytes()[:-1024])
        run_std_case("IO-03", "IO", "Truncated YUV missing V plane rejected", [], expect_rc_zero=False, in_file=no_v)

        d = make_case_dir("IO-04")
        only_y = d / "only_y.yuv"
        only_y.write_bytes(yuv_64_1f.read_bytes()[:4096])
        run_std_case("IO-04", "IO", "Truncated YUV missing chroma planes rejected", [], expect_rc_zero=False, in_file=only_y)

        run_std_case("IO-05", "IO", "1-frame YUV with -f 2 hits EOF and returns rc!=0", [], expect_rc_zero=False, frames=2, in_file=yuv_64_1f)

        d6a = make_case_dir("IO-06a")
        d6b = make_case_dir("IO-06b")
        run_std_case("IO-06a", "IO", "FrameSkip=0 encodes frame 0", ["-fs", "0"], expect_rc_zero=True, frames=1, in_file=yuv_64_2f, verify_hm=True)
        run_std_case("IO-06b", "IO", "FrameSkip=1 encodes frame 1", ["-fs", "1"], expect_rc_zero=True, frames=1, in_file=yuv_64_2f, verify_hm=True)
        diff_ok = (d6a / "str.bin").read_bytes() != (d6b / "str.bin").read_bytes() and (d6a / "rec.yuv").read_bytes() != (d6b / "rec.yuv").read_bytes()
        add_result("IO-06", "IO", "FrameSkip=1 produces different frame/bitstream than FrameSkip=0", diff_ok, "str.bin and rec.yuv differ", f"diff={diff_ok}")

        run_std_case("IO-07", "IO", "FrameSkip=2 past 2-frame EOF rejected", ["-fs", "2"], expect_rc_zero=False, frames=1, in_file=yuv_64_2f)

        d = make_case_dir("IO-08")
        run_std_case("IO-08", "IO", "CLI validation failure (-q 99) preserves pre-existing -b and -o", [], expect_rc_zero=False, qp=99, in_file=yuv_64_1f, pre_files={d / "str.bin": b"KEEP_BS", d / "rec.yuv": b"KEEP_REC"}, check_pre_preserved=True)

        d = make_case_dir("IO-09")
        bad_dir = d / "as_dir"
        bad_dir.mkdir()
        run_std_case("IO-09", "IO", "Unwritable -b (existing directory) rejected", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_b=bad_dir, expect_err_substr="cannot open output bitstream")

        d = make_case_dir("IO-10")
        run_std_case("IO-10", "IO", "Unwritable -o (missing parent dir) preserves pre-existing -b", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_o=d / "missing_sub/rec.yuv", pre_files={d / "str.bin": b"KEEP_BS_BEFORE_RECON_OPEN"}, check_pre_preserved=True, expect_err_substr="cannot open recon")

        if Path("/dev/full").exists():
            run_std_case("IO-11", "IO", "Recon write failure to /dev/full returns rc!=0", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_o="/dev/full")
        else:
            add_result("IO-11", "IO", "/dev/full unavailable on platform", True, "skip", "skipped")

        make_case_dir("IO-12")
        run_std_case("IO-12", "IO", "Relative non-existent alias -b ./same.bin -o same.bin rejected", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_b="./same.bin", custom_o="same.bin", expect_err_substr="must be distinct")

        run_std_case("IO-13", "IO", "Omitting -o writes bitstream only and HM decodes", [], expect_rc_zero=True, in_file=yuv_64_1f, with_recon=False, verify_hm=True)

        d14 = make_case_dir("IO-14")
        cfg_14 = d14 / "cfg_alias.cfg"
        cfg_bytes = cfg_base.read_bytes()
        run_std_case("IO-14", "IO", "Path alias -b == -c preserves config file", ["-c", cfg_14], expect_rc_zero=False, use_cfg=False, in_file=yuv_64_1f, custom_b=cfg_14, pre_files={cfg_14: cfg_bytes}, check_pre_preserved=True, expect_err_substr="config file")

        d15 = make_case_dir("IO-15")
        cfg_15 = d15 / "cfg_alias.cfg"
        run_std_case("IO-15", "IO", "Path alias -o == -c preserves config file", ["-c", cfg_15], expect_rc_zero=False, use_cfg=False, in_file=yuv_64_1f, custom_o=cfg_15, pre_files={cfg_15: cfg_bytes}, check_pre_preserved=True, expect_err_substr="config file")

        d16 = make_case_dir("IO-16")
        ro_rec = d16 / "ro_rec.yuv"
        ro_rec.write_bytes(b"KEEP_READONLY_RECON")
        ro_rec.chmod(0o444)
        try:
            if os.geteuid() != 0:
                run_std_case("IO-16", "IO", "Unwritable -o (read-only file) preserves pre-existing -b", [], expect_rc_zero=False, in_file=yuv_64_1f, custom_o=ro_rec, pre_files={d16 / "str.bin": b"KEEP_BS_BEFORE_RO_RECON"}, check_pre_preserved=True, expect_err_substr="cannot open recon")
            else:
                add_result("IO-16", "IO", "Read-only output skipped under root euid=0", True, "skip", "skipped")
        finally:
            ro_rec.chmod(0o644)

        d17 = make_case_dir("IO-17")
        empty_17 = d17 / "empty.yuv"
        empty_17.write_bytes(b"")
        run_std_case("IO-17", "IO", "Empty input preserves pre-existing -b and -o", [], expect_rc_zero=False, in_file=empty_17, pre_files={d17 / "str.bin": b"KEEP_BS_EMPTY", d17 / "rec.yuv": b"KEEP_REC_EMPTY"}, check_pre_preserved=True)

        d18 = make_case_dir("IO-18")
        run_std_case("IO-18", "IO", "Short 1-frame input with -f 2 preserves pre-existing -b and -o", [], expect_rc_zero=False, frames=2, in_file=yuv_64_1f, pre_files={d18 / "str.bin": b"KEEP_BS_SHORT", d18 / "rec.yuv": b"KEEP_REC_SHORT"}, check_pre_preserved=True)

        # 6. DIM (11)
        run_std_case("DIM-01", "DIM", "66x66 rejected when ConformanceWindowMode=0", ["--ConformanceWindowMode=0"], expect_rc_zero=False, w=66, h=66, in_file=yuv_66_1f)
        for cid, w, h, extra in [
            ("DIM-02", 8, 8, ["--ConformanceWindowMode=1"]),
            ("DIM-03", 16, 16, ["--ConformanceWindowMode=1"]),
            ("DIM-04", 62, 62, ["--ConformanceWindowMode=1"]),
            ("DIM-05", 64, 66, ["--ConformanceWindowMode=1"]),
            ("DIM-06", 66, 64, ["--ConformanceWindowMode=1"]),
            ("DIM-07", 126, 126, ["--ConformanceWindowMode=1"]),
            ("DIM-08", 128, 128, ["--ConformanceWindowMode=0"]),
            ("DIM-09", 130, 130, ["--ConformanceWindowMode=1"]),
        ]:
            run_std_case(cid, "DIM", f"{w}x{h} {' '.join(extra)} encodes & HM decodes exact", extra, expect_rc_zero=True, w=w, h=h, verify_hm=True)

        run_std_case("DIM-10", "DIM", "48x48 w/ MaxPartitionDepth=2 (minMult=32) rejected when ConfWin=0", ["--MaxPartitionDepth=2", "--ConformanceWindowMode=0"], expect_rc_zero=False, w=48, h=48)
        run_std_case("DIM-11", "DIM", "48x48 w/ MaxPartitionDepth=2 (minMult=32) exact when ConfWin=1", ["--MaxPartitionDepth=2", "--ConformanceWindowMode=1"], expect_rc_zero=True, w=48, h=48, verify_hm=True)

        # 7. MODE
        run_std_case("MODE-01", "MODE", "64x64 --mode=exact encodes & HM decodes exact", ["--mode=exact"], expect_rc_zero=True, verify_hm=True)
        run_std_case("MODE-02", "MODE", "64x64 --mode=fast encodes & HM decodes exact recon", ["--mode=fast"], expect_rc_zero=True, verify_hm=True)
        run_std_case("MODE-03", "MODE", "66x66 --mode=fast --ConformanceWindowMode=1 encodes & HM decodes exact recon", ["--mode=fast", "--ConformanceWindowMode=1"], expect_rc_zero=True, w=66, h=66, in_file=yuv_66_1f, verify_hm=True)
        run_std_case("MODE-04", "MODE", "64x64 --mode=fast --MaxPartitionDepth=3 encodes & HM decodes exact recon", ["--mode=fast", "--MaxPartitionDepth=3"], expect_rc_zero=True, verify_hm=True)
        run_std_case("MODE-05", "MODE", "64x64 --mode=fast --QuadtreeTULog2MaxSize=3 encodes & HM decodes exact recon", ["--mode=fast", "--QuadtreeTULog2MaxSize=3"], expect_rc_zero=True, verify_hm=True)
        _, _, _, warning = run_std_case("MODE-RDOQ", "MODE", "Fast uses fixed RDOQ",
                                        ["--mode=fast", "--RDOQ=0", "--RDOQTS=0"], verify_hm=True)
        add_result("MODE-RDOQ-warning", "MODE", "Fast reports ignored RDOQ options",
                   "always uses integer RDOQ" in warning, "RDOQ warning", warning.strip())
        run_std_case("MODE-06", "MODE", "--mode=invalid rejected cleanly", ["--mode=invalid"], expect_rc_zero=False, expect_err_substr="mode")

        # Texture only in the top-left luma CTU triggers local offsets rejected at picture level.
        mixed = bytearray([128]) * (128 * 128 * 3 // 2)
        pattern = make_yuv_bytes(128, 128, 1)
        for row in range(0, 64 * 128, 128):
            mixed[row:row + 64] = pattern[row:row + 64]
        sao_input = fixtures_dir / "sao_mixed.yuv"
        sao_input.write_bytes(mixed)
        d, rc, _, _ = run_std_case(
            "MODE-07", "MODE", "Exact picture-level SAO disable preserves deblocked samples",
            ["--mode=exact", "--SAO=1", "--TestSAODisableAtPictureLevel=1"],
            w=128, h=128, qp=42, in_file=sao_input, verify_hm=True)
        # HM 20.0 encoder leaves rejected offsets in its recon. Pin its bitstream and the decoder's pixels.
        if rc == 0:
            for name, expected in [
                ("str.bin", "d553a385f810463ab83c0eab0cc5f622b021829cc1ba41931d7777c688189b7f"),
                ("rec.yuv", "2b2b3138f4a95579d72576df46c7e657dea91e187065d6865a2dbd0057163d71"),
            ]:
                actual = sha256_bytes((d / name).read_bytes()) if (d / name).is_file() else "missing"
                add_result(f"MODE-07-{name}", "MODE", f"Exact SAO disable {name}", actual == expected, expected, actual)

        # 8. TILE / WPP / Multi-Slice
        yuv_256 = fixtures_dir / "pat_256x256_1f.yuv"
        yuv_256.write_bytes(make_yuv_bytes(256, 256, 1, 29))
        yuv_512x256 = fixtures_dir / "pat_512x256_1f.yuv"
        yuv_512x256.write_bytes(make_yuv_bytes(512, 256, 1, 37))
        yuv_514x258 = fixtures_dir / "pat_514x258_1f.yuv"
        yuv_514x258.write_bytes(make_yuv_bytes(514, 258, 1, 47))
        yuv_576x192 = fixtures_dir / "pat_576x192_1f.yuv"
        yuv_576x192.write_bytes(make_yuv_bytes(576, 192, 1, 41))

        for idx, (desc, extra, w, h, yf) in enumerate([
            ("512x256 2x1 uniform tiles LFCrossTile=1 exact", ["--mode=exact", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--LFCrossTileBoundaryFlag=1"], 512, 256, yuv_512x256),
            ("512x256 2x1 uniform tiles LFCrossTile=0 fast",  ["--mode=fast",  "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--LFCrossTileBoundaryFlag=0"], 512, 256, yuv_512x256),
            ("512x256 2x2 uniform tiles LFCrossTile=1 exact", ["--mode=exact", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=1"], 512, 256, yuv_512x256),
            ("512x256 2x2 uniform tiles LFCrossTile=0 fast",  ["--mode=fast",  "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=0"], 512, 256, yuv_512x256),
            ("576x192 non-uniform 2x2 tiles exact",           ["--mode=exact", "--TileUniformSpacing=0", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--TileColumnWidthArray=4", "--TileRowHeightArray=1"], 576, 192, yuv_576x192),
            ("576x192 non-uniform 2x2 tiles fast",            ["--mode=fast",  "--TileUniformSpacing=0", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--TileColumnWidthArray=4", "--TileRowHeightArray=1"], 576, 192, yuv_576x192),
            ("256x256 WPP enabled exact",                     ["--mode=exact", "--WaveFrontSynchro=1"], 256, 256, yuv_256),
            ("256x256 WPP enabled fast",                      ["--mode=fast",  "--WaveFrontSynchro=1"], 256, 256, yuv_256),
            ("256x256 Multi-Slice Mode=1 Arg=5 LFCross=1 exact", ["--mode=exact", "--SliceMode=1", "--SliceArgument=5", "--LFCrossSliceBoundaryFlag=1"], 256, 256, yuv_256),
            ("256x256 Multi-Slice Mode=1 Arg=5 LFCross=0 fast",  ["--mode=fast",  "--SliceMode=1", "--SliceArgument=5", "--LFCrossSliceBoundaryFlag=0"], 256, 256, yuv_256),
            ("512x256 2x2 tiles + SliceMode=3 Arg=1 LFCross=0 exact", ["--mode=exact", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=3", "--SliceArgument=1", "--LFCrossTileBoundaryFlag=0", "--LFCrossSliceBoundaryFlag=0"], 512, 256, yuv_512x256),
            ("512x256 2x2 tiles + SliceMode=3 Arg=1 LFCross=0 fast",  ["--mode=fast",  "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=3", "--SliceArgument=1", "--LFCrossTileBoundaryFlag=0", "--LFCrossSliceBoundaryFlag=0"], 512, 256, yuv_512x256),
            ("512x256 2x2 tiles + SliceMode=1 Arg=3 + SAO fast",      ["--mode=fast",  "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=1", "--SliceArgument=3", "--SAO=1"], 512, 256, yuv_512x256),
        ], start=1):
            run_std_case(f"TILE-{idx:02d}", "TILE", desc, extra, expect_rc_zero=True, w=w, h=h, in_file=yf, verify_hm=True)

        for idx, (desc, extra, w, h, yf) in enumerate([
            ("Tiles + WPP simultaneously rejected", ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--WaveFrontSynchro=1"], 512, 256, yuv_512x256),
            ("64x64 2 tile cols (<256px min width) rejected", ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=1"], 64, 64, yuv_64_1f),
            ("Unsupported SliceMode=2 rejected", ["--SliceMode=2", "--SliceArgument=500"], 256, 256, yuv_256),
            ("SliceMode=1 with SliceArgument=0 rejected", ["--SliceMode=1", "--SliceArgument=0"], 256, 256, yuv_256),
            ("Non-uniform TileColumnWidthArray uint32 wraparound rejected", ["--TileUniformSpacing=0", "--NumTileColumnsMinus1=3", "--TileColumnWidthArray=2147483647,2147483647,4"], 512, 256, yuv_512x256),
            ("NumTileColumnsMinus1=INT_MAX rejected cleanly", ["--TileUniformSpacing=1", "--NumTileColumnsMinus1=2147483647"], 512, 256, yuv_512x256),
        ], start=14):
            run_std_case(f"TILE-{idx:02d}", "TILE", desc, extra, expect_rc_zero=False, w=w, h=h, in_file=yf)

        # Three tiles share a slice. At the central corner only the bottom-right tile is isolated.
        corner = ["--mode=fast", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1",
                  "--NumTileRowsMinus1=1", "--SliceMode=3", "--SliceArgument=3",
                  "--LFCrossTileBoundaryFlag=1", "--LFCrossSliceBoundaryFlag=0"]
        run_std_case("TILE-CORNER-0", "TILE", "Fast 3+1 tiles, DBF/SAO off",
                     corner + ["--SAO=0", "--LoopFilterDisable=1"], w=512, h=256, qp=32, verify_hm=True)
        d, rc, _, _ = run_std_case("TILE-CORNER-1", "TILE", "Fast 3+1 tiles, DBF/SAO on",
                                   corner + ["--SAO=1", "--LoopFilterDisable=0"], w=512, h=256, qp=32, verify_hm=True)
        # Keep the 838abd9 bitstream and its HM 20.0 decoded pixels even on hosts without HM.
        if rc == 0:
            for name, expected in [
                ("str.bin", "922269494baefba7a0ee7772f7336e70ff6ecfd0881df2a89d204657e9b337af"
                 if args.rmd_recon_ref else "86045603dad39bcbc52e428c0bfb6cde8de17aff039248f53e804bd81c9d7901"),
                ("rec.yuv", "26a547903ef42f09d9e82233a97da0ca6c8c6be32773e2ed08d39839feb8ce51"
                 if args.rmd_recon_ref else "0c6990686751dbe6687656dd807e073f43e8a40b5228daf86f4848d3eec8804a"),
            ]:
                actual = sha256_bytes((d / name).read_bytes()) if (d / name).is_file() else "missing"
                add_result(f"TILE-CORNER-{name}", "TILE", f"Fast 3+1 tiles {name}", actual == expected, expected, actual)

        run_std_case(
            "TILE-20",
            "TILE",
            "512x256 2x2 tiles + SliceMode=3 Arg=2147483647 fast",
            ["--mode=fast", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--SliceMode=3", "--SliceArgument=2147483647"],
            expect_rc_zero=True,
            w=512,
            h=256,
            in_file=yuv_512x256,
            verify_hm=True,
        )

        for idx, (desc, extra, w, h, yf) in enumerate([
            ("512x256 2x2 tiles LFCrossTile=1 SAO=1 SAOLcuBoundary=1 fast", ["--mode=fast", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=1", "--SAO=1", "--SAOLcuBoundary=1"], 512, 256, yuv_512x256),
            ("514x258 2x2 tiles LFCrossTile=1 SAO=1 ConfWin=1 fast",        ["--mode=fast", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=1", "--SAO=1", "--ConformanceWindowMode=1"], 514, 258, yuv_514x258),
            ("514x258 2x2 tiles LFCrossTile=0 SAO=1 ConfWin=1 fast",        ["--mode=fast", "--TileUniformSpacing=1", "--NumTileColumnsMinus1=1", "--NumTileRowsMinus1=1", "--LFCrossTileBoundaryFlag=0", "--SAO=1", "--ConformanceWindowMode=1"], 514, 258, yuv_514x258),
            ("256x256 Multi-Slice Mode=1 Arg=5 LFCross=1 SAO=1 fast",        ["--mode=fast", "--SliceMode=1", "--SliceArgument=5", "--LFCrossSliceBoundaryFlag=1", "--SAO=1"], 256, 256, yuv_256),
            ("256x256 Multi-Slice Mode=1 Arg=3 LFCross=0 SAO=1 SAOBnd=1 fast",["--mode=fast", "--SliceMode=1", "--SliceArgument=3", "--LFCrossSliceBoundaryFlag=0", "--SAO=1", "--SAOLcuBoundary=1"], 256, 256, yuv_256),
        ], start=21):
            run_std_case(f"TILE-{idx:02d}", "TILE", desc, extra, expect_rc_zero=True, w=w, h=h, in_file=yf, verify_hm=True)

        # 9. FAST (24)
        chk_64 = bytearray()
        for y in range(64):
            for x in range(64):
                chk_64.append(240 if (((x // 8) ^ (y // 8)) & 1) else 16)
        chk_64.extend([128] * (2 * 32 * 32))
        yuv_chk_64 = fixtures_dir / "chk_64x64_1f.yuv"
        yuv_chk_64.write_bytes(bytes(chk_64))

        yuv_128 = fixtures_dir / "pat_128x128_1f.yuv"
        yuv_128.write_bytes(make_yuv_bytes(128, 128, 1, 53))

        yuv_64_3f = fixtures_dir / "pat_64x64_3f.yuv"
        yuv_64_3f.write_bytes(make_yuv_bytes(64, 64, 3, 61))

        for idx, (depth, tu_max) in enumerate([(1, 2), (1, 3), (1, 4), (2, 2), (2, 3), (3, 2)], start=1):
            run_std_case(
                f"FAST-{idx:02d}",
                "FAST",
                f"--mode=fast SIZE_NxN multi-level RQT depth={depth} tuLog2Max={tu_max}",
                ["--mode=fast", f"--MaxPartitionDepth={depth}", f"--QuadtreeTULog2MaxSize={tu_max}", "--QuadtreeTULog2MinSize=2"],
                expect_rc_zero=True,
                w=64,
                h=64,
                qp=22,
                in_file=yuv_chk_64,
                verify_hm=True,
            )

        for idx, (desc, extra, ok, w, h, frames, qp_val, yf, err_sub) in enumerate([
            ("--mode=fast TransformSkip=1 TransformSkipFast=0 HM exact",           ["--mode=fast", "--TransformSkip=1", "--TransformSkipFast=0"],             True,  64,  64, 1, 22, yuv_chk_64, ""),
            ("--mode=fast TransformSkip=0 HM exact",                               ["--mode=fast", "--TransformSkip=0"],                                 True,  64,  64, 1, 32, yuv_64_1f,  ""),
            ("--mode=fast SignHideFlag=0 HM exact",                                ["--mode=fast", "--SignHideFlag=0"],                                  True,  64,  64, 1, 27, yuv_64_1f,  ""),
            ("--mode=fast StrongIntraSmoothing=0 HM exact",                        ["--mode=fast", "--StrongIntraSmoothing=0"],                          True,  64,  64, 1, 32, yuv_64_1f,  ""),
            ("--mode=fast SAOLcuBoundary=1 SAO=1 HM exact",                        ["--mode=fast", "--SAO=1", "--SAOLcuBoundary=1"],                     True, 128, 128, 1, 32, yuv_128,    ""),
            ("--mode=fast TestSAODisableAtPictureLevel=1 SAO=1 rejected cleanly",  ["--mode=fast", "--SAO=1", "--TestSAODisableAtPictureLevel=1"],       False, 128, 128, 1, 32, yuv_128,   "TestSAODisableAtPictureLevel"),
            ("--mode=fast LoopFilterDisable=1 HM exact",                           ["--mode=fast", "--LoopFilterDisable=1"],                             True, 128, 128, 1, 32, yuv_128,    ""),
            ("--mode=fast QP=0 checkerboard HM exact",                             ["--mode=fast"],                                                      True,  64,  64, 1,  0, yuv_chk_64, ""),
            ("--mode=fast QP=51 checkerboard HM exact",                            ["--mode=fast"],                                                      True,  64,  64, 1, 51, yuv_chk_64, ""),
            ("--mode=fast 3-frame reuse SAO=1 HM exact",                           ["--mode=fast", "--SAO=1"],                                           True,  64,  64, 3, 32, yuv_64_3f,  ""),
        ], start=7):
            run_std_case(f"FAST-{idx:02d}", "FAST", desc, extra, expect_rc_zero=ok, w=w, h=h, frames=frames, qp=qp_val, in_file=yf, verify_hm=ok, expect_err_substr=err_sub)

        # B + LUT H on 838abd9. Include partial CTUs and state reuse across two frames.
        d, rc, _, _ = run_std_case("FAST-STAGES", "FAST", "Gradient10 clipped CTUs",
                                   ["--mode=fast", "--ConformanceWindowMode=1"],
                                   w=130, h=98, frames=2, qp=27, verify_hm=True)
        if rc == 0:
            for name, expected in [
                ("str.bin", "fa52ca90593847a45512ca93d1b52a829310f273b501332e6aafd4a59b3be127"
                 if args.rmd_recon_ref else "2b62c827294125a5ea7879dd1db2b1c7dab1dc2787882d01c684de1c0a75788a"),
                ("rec.yuv", "bb6a771bfc10ea0a896f05c7b3f2b924fdd171dbc65b1601b8cfd71f3b95a20a"
                 if args.rmd_recon_ref else "eae48410cf502dcbc5833f6b755c99c287159b996b60240e5be20a9131190e4a"),
            ]:
                actual = sha256_bytes((d / name).read_bytes()) if (d / name).is_file() else "missing"
                add_result(f"FAST-STAGES-{name}", "FAST", f"B + LUT H {name}", actual == expected, expected, actual)

        for qp in (21, 23, 29, 36, 38):
            run_std_case(f"FAST-LUT-{qp}", "FAST", f"Header LUT QP={qp}", ["--mode=fast"],
                         expect_rc_zero=True, qp=qp, in_file=yuv_64_1f, verify_hm=True)

        # High-contrast chroma texture with QuadtreeTULog2MaxSize=3 exercises multi-TB chroma TransformSkip causality.
        chroma_ts_buf = bytearray()
        for y in range(64):
            for x in range(64):
                chroma_ts_buf.append((240 if ((x // 4) ^ (y // 4)) & 1 else 16))
        for y in range(32):
            for x in range(32):
                edge = (x % 4 == 0) or (y % 4 == 0)
                chroma_ts_buf.append(245 if edge else (20 + ((x * 11 + y * 7) & 0x3F)))
        for y in range(32):
            for x in range(32):
                chroma_ts_buf.append(238 if ((x ^ y) & 1) else 18)
        yuv_chroma_ts = fixtures_dir / "chroma_ts_64x64_1f.yuv"
        yuv_chroma_ts.write_bytes(bytes(chroma_ts_buf))

        for cid, desc, extra, qp_val in [
            ("FAST-CHROMA-TS-01", "--mode=fast tuMax=3 TS=1 TS_Fast=0 QP=12 HM exact",
             ["--mode=fast", "--QuadtreeTULog2MaxSize=3", "--TransformSkip=1", "--TransformSkipFast=0"], 12),
            ("FAST-CHROMA-TS-02", "--mode=fast tuMax=3 TS=1 TS_Fast=0 QP=22 HM exact",
             ["--mode=fast", "--QuadtreeTULog2MaxSize=3", "--TransformSkip=1", "--TransformSkipFast=0"], 22),
            ("FAST-CHROMA-TS-03", "--mode=fast tuMax=3 TS=1 TS_Fast=1 QP=12 HM exact",
             ["--mode=fast", "--QuadtreeTULog2MaxSize=3", "--TransformSkip=1", "--TransformSkipFast=1"], 12),
        ]:
            run_std_case(cid, "FAST", desc, extra, expect_rc_zero=True, w=64, h=64, qp=qp_val,
                         in_file=yuv_chroma_ts, verify_hm=True)

        passed_count = sum(1 for r in results if r["passed"])
        failed = [r for r in results if not r["passed"]]
        by_group = {}
        for r in results:
            g = r["group"]
            by_group.setdefault(g, {"total": 0, "passed": 0, "failed": 0})
            by_group[g]["total"] += 1
            if r["passed"]:
                by_group[g]["passed"] += 1
            else:
                by_group[g]["failed"] += 1

        summary = {
            "encoder": str(enc_path),
            "hm_decoder": hm_dec or None,
            "hm_skipped": skipped_hm,
            "total": len(results),
            "passed": passed_count,
            "failed": len(failed),
            "by_group": by_group,
            "results": results,
        }
        if args.json_out:
            Path(args.json_out).write_text(json.dumps(summary, indent=2), encoding="utf-8")

        hm_status = "enabled" if hm_dec else f"disabled (hm_skipped={skipped_hm})"
        print(f"CLI/IO Regression: {passed_count}/{len(results)} passed ({len(failed)} failed) [hm_decoder={hm_status}]")
        for g, st in by_group.items():
            print(f"  {g:5s}: {st['passed']}/{st['total']} passed ({st['failed']} failed)")
        if failed:
            print("\nFAILED CASES:")
            for r in failed:
                print(f"  [{r['id']}] {r['description']}\n     expected: {r['expected']}\n     actual:   {r['actual']}")
            return 1
        return 0


if __name__ == "__main__":
    sys.exit(main())
