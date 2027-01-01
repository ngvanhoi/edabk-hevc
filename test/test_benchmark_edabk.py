#!/usr/bin/env python3
"""Regression tests for benchmark_edabk parameter generation and anchor reuse rules."""

import csv
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

TEST_DIR = Path(__file__).resolve().parent
EDABK_ROOT = TEST_DIR.parent
sys.path.insert(0, str(TEST_DIR))

import benchmark_edabk as bm  # noqa: E402

_MISSING = object()


class BenchmarkUtilsTest(unittest.TestCase):
    def test_build_x265_cmd_uses_standalone_cli_with_repeat_headers_no_info_and_recon(self):
        cmd_st = bm.build_x265_cmd(
            "x265", Path("in.yuv"), 1280, 720, 60, 90, "slow", 32, True, Path("out.hevc"), Path("rec.yuv")
        )
        self.assertEqual(cmd_st[0], "x265")
        self.assertIn("--repeat-headers", cmd_st)
        self.assertIn("--no-info", cmd_st)
        self.assertIn("--no-progress", cmd_st)
        self.assertIn("--no-wpp", cmd_st)
        self.assertEqual(cmd_st[cmd_st.index("--fps") + 1], "60/1")
        self.assertEqual(cmd_st[cmd_st.index("--qp") + 1], "32")
        self.assertEqual(cmd_st[cmd_st.index("--keyint") + 1], "1")
        self.assertEqual(cmd_st[cmd_st.index("--aq-mode") + 1], "0")
        self.assertEqual(cmd_st[cmd_st.index("--pools") + 1], "none")
        self.assertEqual(cmd_st[cmd_st.index("--frame-threads") + 1], "1")
        self.assertEqual(cmd_st[cmd_st.index("--recon") + 1], "rec.yuv")
        self.assertEqual(cmd_st[cmd_st.index("--output") + 1], "out.hevc")

        cmd_mt = bm.build_x265_cmd(
            "x265", Path("in.yuv"), 1920, 1080, 29.97, 90, "medium", 27, False, Path("out.hevc"), Path("rec.yuv")
        )
        self.assertEqual(cmd_mt[cmd_mt.index("--fps") + 1], "29.97")
        self.assertIn("--repeat-headers", cmd_mt)
        self.assertIn("--no-info", cmd_mt)
        self.assertIn("--recon", cmd_mt)
        self.assertNotIn("--pools", cmd_mt)
        self.assertNotIn("--frame-threads", cmd_mt)
        self.assertNotIn("--no-wpp", cmd_mt)

    def test_format_x265_fps_and_resolve_executable(self):
        self.assertEqual(bm.format_x265_fps(60), "60/1")
        self.assertEqual(bm.format_x265_fps(60.0), "60/1")
        self.assertEqual(bm.format_x265_fps("60"), "60/1")
        self.assertEqual(bm.format_x265_fps(29.97), "29.97")
        self.assertEqual(bm.format_x265_fps("23.976"), "23.976")

        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            sub = td_path / "bin"
            sub.mkdir()
            exe = sub / "fake_x265"
            exe.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            exe.chmod(0o755)

            old_cwd = Path.cwd()
            try:
                os.chdir(td_path)
                resolved = bm.resolve_executable("./bin/fake_x265")
                self.assertTrue(Path(resolved).is_absolute())
                self.assertEqual(Path(resolved), exe.resolve())
                self.assertEqual(bm.resolve_executable("./bin/missing_x265"), "")
            finally:
                os.chdir(old_cwd)

    def test_files_equal_and_verify_rec_size(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            payload = b"A" * (1024 * 1024 + 37)
            pa = td_path / "a.bin"
            pb = td_path / "b.bin"
            pc = td_path / "c.bin"
            pd = td_path / "d.bin"
            pa.write_bytes(payload)
            pb.write_bytes(payload)
            pc.write_bytes(payload[:-1] + b"B")  # diff beyond 1 MiB chunk boundary
            pd.write_bytes(payload[:-1])

            self.assertTrue(bm.files_equal(pa, pb))
            self.assertFalse(bm.files_equal(pa, pc))
            self.assertFalse(bm.files_equal(pa, pd))
            self.assertEqual(bm.file_sha256(pa), hashlib.sha256(payload).hexdigest())

            rec_ok = td_path / "ok.yuv"
            rec_ok.write_bytes(b"\x00" * (16 * 16 * 3 // 2 * 2))
            bm.verify_rec_size(rec_ok, 16, 16, 2, "ok")

            rec_short = td_path / "short.yuv"
            rec_short.write_bytes(b"\x00" * (16 * 16 * 3 // 2 * 1))
            with self.assertRaisesRegex(RuntimeError, "Recon size mismatch"):
                bm.verify_rec_size(rec_short, 16, 16, 2, "short")

    def test_reuse_edabk_exact_without_x265_info(self):
        anchor_clip = {
            "configs": {
                "edabk-exact (1T)": [
                    {"qp": qp, "fps": 0.3, "bitrate_kbps": 1000.0}
                    for qp in (22, 27, 32, 37)
                ]
            }
        }
        reused = bm.find_reusable_runs(anchor_clip, "edabk-exact (1T)", [22, 27, 32, 37])
        self.assertIsNotNone(reused)
        self.assertEqual([r["qp"] for r in reused], [22, 27, 32, 37])

    def test_reuse_x265_rejects_missing_or_incompatible_x265_info(self):
        qps = [22, 27, 32, 37]

        legacy_clip = {
            "configs": {
                "x265-slow (1T)": [{"qp": qp, "bitrate_kbps": 1000.0} for qp in qps]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(legacy_clip, "x265-slow (1T)", qps, expected_x265_info=False)
        )

        true_info_clip = {
            "configs": {
                "x265-slow (1T)": [{"qp": qp, "x265_info": True} for qp in qps]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(true_info_clip, "x265-slow (1T)", qps, expected_x265_info=False)
        )

        int_info_clip = {
            "configs": {
                "x265-slow (1T)": [{"qp": qp, "x265_info": 0} for qp in qps]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(int_info_clip, "x265-slow (1T)", qps, expected_x265_info=False)
        )

        partial_clip = {
            "configs": {
                "x265-slow (1T)": [
                    {"qp": 22, "x265_info": False},
                    {"qp": 27, "x265_info": False},
                    {"qp": 32},
                    {"qp": 37, "x265_info": False},
                ]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(partial_clip, "x265-slow (1T)", qps, expected_x265_info=False)
        )

        ffmpeg_only_clip = {
            "configs": {
                "x265-slow (1T)": [{"qp": qp, "x265_info": False, "bitrate_kbps": 900.0} for qp in qps]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(
                ffmpeg_only_clip,
                "x265-slow (1T)",
                qps,
                expected_x265_info=False,
                expected_x265_runner=bm.X265_RUNNER,
            )
        )

        wrong_runner_clip = {
            "configs": {
                "x265-slow (1T)": [
                    {"qp": qp, "x265_info": False, "x265_runner": "ffmpeg-libx265", "bitrate_kbps": 900.0}
                    for qp in qps
                ]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(
                wrong_runner_clip,
                "x265-slow (1T)",
                qps,
                expected_x265_info=False,
                expected_x265_runner=bm.X265_RUNNER,
            )
        )

        valid_clip = {
            "configs": {
                "x265-slow (1T)": [
                    {
                        "qp": qp,
                        "x265_info": False,
                        "x265_runner": bm.X265_RUNNER,
                        "x265_recon": True,
                        "bitrate_kbps": 900.0,
                        "y_psnr_db": 40.0,
                        "yuv_psnr_db": 41.0,
                    }
                    for qp in qps
                ]
            }
        }
        reused = bm.find_reusable_runs(
            valid_clip,
            "x265-slow (1T)",
            qps,
            expected_x265_info=False,
            expected_x265_runner=bm.X265_RUNNER,
            expected_x265_recon=True,
            require_valid_metrics=True,
        )
        self.assertIsNotNone(reused)
        self.assertTrue(
            all(
                r.get("x265_info") is False
                and r.get("x265_runner") == bm.X265_RUNNER
                and r.get("x265_recon") is True
                for r in reused
            )
        )

        # Reject missing, False, or non-bool x265_recon, and missing RD metrics
        for idx, key, val in (
            (1, "x265_recon", _MISSING),
            (1, "x265_recon", False),
            (1, "x265_recon", 1),
            (2, "yuv_psnr_db", _MISSING),
        ):
            bad_runs = [dict(r) for r in valid_clip["configs"]["x265-slow (1T)"]]
            if val is _MISSING:
                del bad_runs[idx][key]
            else:
                bad_runs[idx][key] = val
            self.assertIsNone(
                bm.find_reusable_runs(
                    {"configs": {"x265-slow (1T)": bad_runs}},
                    "x265-slow (1T)",
                    qps,
                    expected_x265_info=False,
                    expected_x265_runner=bm.X265_RUNNER,
                    expected_x265_recon=True,
                    require_valid_metrics=True,
                )
            )

    def test_gen1_anchor_allows_exact_and_rejects_legacy_x265(self):
        gen1_path = EDABK_ROOT / "docs/reports/data/gen1-full90f-results.json"
        if not gen1_path.is_file():
            self.skipTest("gen1-full90f-results.json not present")
        gen1 = json.loads(gen1_path.read_text(encoding="utf-8"))
        first_clip = next(iter(gen1["clips"].values()))
        self.assertIsNotNone(bm.find_reusable_runs(first_clip, "edabk-exact (1T)", [22, 27, 32, 37]))
        self.assertIsNone(
            bm.find_reusable_runs(
                first_clip,
                "x265-slow (1T)",
                [22, 27, 32, 37],
                expected_x265_info=False,
                expected_x265_runner=bm.X265_RUNNER,
                expected_x265_recon=True,
                require_valid_metrics=True,
            )
        )
        self.assertIsNone(
            bm.find_reusable_runs(
                first_clip,
                "x265-medium (MT)",
                [32],
                expected_x265_info=False,
                expected_x265_runner=bm.X265_RUNNER,
                expected_x265_recon=True,
                require_valid_metrics=True,
            )
        )

    def test_gen2_baseline_anchor_allows_exact_and_x265_cli_reuse(self):
        gen2_base_path = EDABK_ROOT / "docs/reports/data/gen2-baseline-full90f-results.json"
        if not gen2_base_path.is_file():
            self.skipTest("gen2-baseline-full90f-results.json not present")
        gen2_base = json.loads(gen2_base_path.read_text(encoding="utf-8"))
        entries = [
            {
                "name": cname,
                "width": cdata["width"],
                "height": cdata["height"],
                "fps": cdata["fps"],
                "frames": cdata["frames"],
                "sha256": cdata.get("sha256"),
            }
            for cname, cdata in gen2_base["clips"].items()
        ]
        qps = [22, 27, 32, 37]
        self.assertIsNotNone(bm.load_anchor_json(gen2_base_path, "full_90f", entries, require_exact_qps=qps))
        for cdata in gen2_base["clips"].values():
            self.assertIsNotNone(bm.find_reusable_runs(cdata, "edabk-exact (1T)", qps, require_valid_metrics=True))
            for preset in ("ultrafast", "medium", "slow", "veryslow"):
                self.assertIsNotNone(
                    bm.find_reusable_runs(cdata, f"x265-{preset} (1T)", qps, **bm.X265_REUSE_CHECKS)
                )
            self.assertIsNotNone(bm.find_reusable_runs(cdata, "x265-medium (MT)", [32], **bm.X265_REUSE_CHECKS))

    def test_ci_style_merge_preserves_x265_metadata(self):
        prof0 = {
            "dataset_set": "full_90f",
            "git_commit": "abc1234",
            "compiler": "g++ 15.2.0",
            "modes": ["fast"],
            "qps": [22, 27, 32, 37],
            "x265_info": bm.X265_INFO_ENABLED,
            "x265_runner": bm.X265_RUNNER,
            "x265_recon": bm.X265_WRITE_RECON,
            "clips": {
                "FourPeople_720p60": {
                    "width": 1280,
                    "height": 720,
                    "fps": 60,
                    "frames": 90,
                    "configs": {
                        "x265-slow (1T)": [
                            {
                                "qp": qp,
                                "x265_info": bm.X265_INFO_ENABLED,
                                "x265_runner": bm.X265_RUNNER,
                                "x265_recon": bm.X265_WRITE_RECON,
                                "bitrate_kbps": 10000.0,
                                "y_psnr_db": 40.0,
                                "yuv_psnr_db": 41.0,
                            }
                            for qp in (22, 27, 32, 37)
                        ]
                    },
                    "bdrate_vs_edabk": {},
                }
            },
        }
        prof0["clips"]["FourPeople_720p60"]["anchor_label"] = "edabk-exact (1T)"
        per_clip = {
            "dataset_set": prof0["dataset_set"],
            "git_commit": prof0["git_commit"],
            "compiler": prof0["compiler"],
            "modes": prof0["modes"],
            "qps": prof0["qps"],
            "tile_configs": ["1x1"],
            "x265_info": prof0.get("x265_info"),
            "x265_runner": prof0.get("x265_runner"),
            "x265_recon": prof0.get("x265_recon"),
            "clips": {"FourPeople_720p60": prof0["clips"]["FourPeople_720p60"]},
        }
        agg = {
            "dataset_set": "full_90f",
            "commit_sha": "abc1234",
            "modes": per_clip["modes"],
            "tile_configs": per_clip.get("tile_configs", []),
            "qps": per_clip["qps"],
            "anchor_label": per_clip["clips"]["FourPeople_720p60"].get("anchor_label"),
            "x265_info": per_clip.get("x265_info"),
            "x265_runner": per_clip.get("x265_runner"),
            "x265_recon": per_clip.get("x265_recon"),
            "clips": {"FourPeople_720p60": per_clip["clips"]["FourPeople_720p60"]},
        }
        self.assertIs(agg["x265_info"], False)
        self.assertEqual(agg["x265_runner"], "x265-cli")
        self.assertIs(agg["x265_recon"], True)
        self.assertEqual(agg["anchor_label"], "edabk-exact (1T)")
        reused = bm.find_reusable_runs(
            agg["clips"]["FourPeople_720p60"],
            "x265-slow (1T)",
            [22, 27, 32, 37],
            expected_x265_info=False,
            expected_x265_runner="x265-cli",
            expected_x265_recon=True,
            require_valid_metrics=True,
        )
        self.assertIsNotNone(reused)
        self.assertEqual(len(reused), 4)

    def test_rd_metric_validation_blocks_non_positive_and_non_finite(self):
        good = {"bitrate_kbps": 100.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
        self.assertIsNone(bm.find_invalid_rd_metric(good))
        self.assertTrue(bm.has_valid_rd_metrics(good))

        for bad_rate in (0, 0.0, -1, -50.5, float("nan"), float("inf"), float("-inf"), True):
            r = dict(good, bitrate_kbps=bad_rate)
            self.assertEqual(bm.find_invalid_rd_metric(r), "bitrate_kbps")
            self.assertFalse(bm.has_valid_rd_metrics(r))

        for metric in ("y_psnr_db", "yuv_psnr_db"):
            for bad_val in (float("nan"), float("inf"), float("-inf"), False):
                r = dict(good)
                r[metric] = bad_val
                self.assertEqual(bm.find_invalid_rd_metric(r), metric)
                self.assertFalse(bm.has_valid_rd_metrics(r))

        rates = [100.0, 200.0, 400.0, 800.0]
        psnrs = [34.0, 36.0, 38.0, 40.0]
        for bad_rate in (0.0, -10.0, float("nan"), float("inf")):
            self.assertIsNone(bm.bjontegaard_bdrate(rates, psnrs, [100.0, bad_rate, 400.0, 800.0], psnrs))
        self.assertIsNone(bm.bjontegaard_bdrate(rates, psnrs, rates, [34.0, float("nan"), 38.0, 40.0]))
        self.assertIsNone(bm.bjontegaard_bdrate(rates, psnrs, rates, [34.0, float("inf"), 38.0, 40.0]))

        with tempfile.TemporaryDirectory() as td:
            anchor_path = Path(td) / "bad_anchor.json"
            anchor_path.write_text(
                json.dumps(
                    self._make_anchor_doc(
                        [
                            {"qp": 22, "bitrate_kbps": 800.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0},
                            {"qp": 27, "bitrate_kbps": 0.0, "y_psnr_db": 38.0, "yuv_psnr_db": 39.0},
                            {"qp": 32, "bitrate_kbps": 200.0, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
                            {"qp": 37, "bitrate_kbps": 100.0, "y_psnr_db": 34.0, "yuv_psnr_db": 35.0},
                        ]
                    )
                ),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "Invalid metric 'bitrate_kbps'"):
                bm.load_anchor_json(
                    anchor_path, "full_90f", self._make_sample_entry(), require_exact_qps=[22, 27, 32, 37]
                )

            valid_runs = [
                {"qp": qp, "bitrate_kbps": 1000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                for qp in (22, 27, 32, 37)
            ]
            doc_with_sha = self._make_anchor_doc(valid_runs)
            doc_with_sha["cfg_sha256"] = "old"
            doc_with_sha["clips"]["FourPeople_720p60"]["sha256"] = "deadbeef"
            sha_anchor_path = Path(td) / "sha_anchor.json"
            sha_anchor_path.write_text(json.dumps(doc_with_sha), encoding="utf-8")

            entry_match = [dict(self._make_sample_entry()[0], sha256="deadbeef")]
            self.assertIsNotNone(bm.load_anchor_json(sha_anchor_path, "full_90f", entry_match, [22, 27, 32, 37]))

            with self.assertRaisesRegex(ValueError, "cfg_sha256 mismatch"):
                bm.load_anchor_json(sha_anchor_path, "full_90f", entry_match, [22, 27, 32, 37], cfg_sha256="new")
            self.assertIsNotNone(bm.load_anchor_json(sha_anchor_path, "full_90f", entry_match, cfg_sha256="new"))

            entry_mismatch = [dict(self._make_sample_entry()[0], sha256="cafebabe")]
            with self.assertRaisesRegex(ValueError, "sha256 mismatch"):
                bm.load_anchor_json(sha_anchor_path, "full_90f", entry_mismatch, [22, 27, 32, 37])

            # Legacy anchor omitting sha256 remains backwards-compatible
            doc_no_sha = self._make_anchor_doc(valid_runs)
            no_sha_path = Path(td) / "no_sha_anchor.json"
            no_sha_path.write_text(json.dumps(doc_no_sha), encoding="utf-8")
            self.assertIsNotNone(bm.load_anchor_json(no_sha_path, "full_90f", entry_mismatch, [22, 27, 32, 37]))

        # Also verify find_reusable_runs rejects bitrate_kbps <= 0 when require_valid_metrics=True
        bad_x265 = {
            "configs": {
                "x265-slow (1T)": [
                    {
                        "qp": qp,
                        "x265_info": False,
                        "x265_runner": bm.X265_RUNNER,
                        "x265_recon": True,
                        "bitrate_kbps": (0.0 if qp == 32 else 900.0),
                        "y_psnr_db": 40.0,
                        "yuv_psnr_db": 41.0,
                    }
                    for qp in (22, 27, 32, 37)
                ]
            }
        }
        self.assertIsNone(
            bm.find_reusable_runs(
                bad_x265,
                "x265-slow (1T)",
                [22, 27, 32, 37],
                expected_x265_info=False,
                expected_x265_runner=bm.X265_RUNNER,
                expected_x265_recon=True,
                require_valid_metrics=True,
            )
        )

    def _make_sample_entry(self):
        return [{"name": "FourPeople_720p60", "width": 1280, "height": 720, "fps": 60, "frames": 90}]

    def _make_anchor_doc(self, exact_runs):
        configs = {}
        if exact_runs is not None:
            configs["edabk-exact (1T)"] = exact_runs
        return {
            "dataset_set": "full_90f",
            "clips": {
                "FourPeople_720p60": {
                    "width": 1280,
                    "height": 720,
                    "fps": 60,
                    "frames": 90,
                    "configs": configs,
                }
            },
        }

    def test_load_anchor_json_rejects_missing_or_mismatched_exact_qps(self):
        entries = self._make_sample_entry()
        req_qps = [22, 27, 32, 37]

        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)

            # 1. Missing edabk-exact (1T)
            p_missing = td_path / "missing_exact.json"
            p_missing.write_text(json.dumps(self._make_anchor_doc(None)), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Missing 'edabk-exact \\(1T\\)'"):
                bm.load_anchor_json(p_missing, "full_90f", entries, require_exact_qps=req_qps)

            # 2. Missing one QP (only 22, 27, 32)
            p_partial = td_path / "partial_qps.json"
            p_partial.write_text(
                json.dumps(
                    self._make_anchor_doc(
                        [
                            {"qp": qp, "bitrate_kbps": 10000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                            for qp in (22, 27, 32)
                        ]
                    )
                ),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "Incomplete or mismatched QPs"):
                bm.load_anchor_json(p_partial, "full_90f", entries, require_exact_qps=req_qps)

            # 3. Mismatched QPs (20, 25, 30, 35)
            p_mismatch = td_path / "mismatch_qps.json"
            p_mismatch.write_text(
                json.dumps(
                    self._make_anchor_doc(
                        [
                            {"qp": qp, "bitrate_kbps": 10000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                            for qp in (20, 25, 30, 35)
                        ]
                    )
                ),
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "Incomplete or mismatched QPs"):
                bm.load_anchor_json(p_mismatch, "full_90f", entries, require_exact_qps=req_qps)

            # 4. Missing required metric on one QP
            bad_runs = [
                {"qp": qp, "bitrate_kbps": 10000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                for qp in req_qps
            ]
            del bad_runs[2]["yuv_psnr_db"]
            p_bad_metric = td_path / "bad_metric.json"
            p_bad_metric.write_text(json.dumps(self._make_anchor_doc(bad_runs)), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Invalid metric 'yuv_psnr_db'"):
                bm.load_anchor_json(p_bad_metric, "full_90f", entries, require_exact_qps=req_qps)

            # 5. Valid 4-QP exact anchor passes
            p_valid = td_path / "valid.json"
            p_valid.write_text(
                json.dumps(
                    self._make_anchor_doc(
                        [
                            {"qp": qp, "bitrate_kbps": 10000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                            for qp in req_qps
                        ]
                    )
                ),
                encoding="utf-8",
            )
            loaded = bm.load_anchor_json(p_valid, "full_90f", entries, require_exact_qps=req_qps)
            self.assertIn("FourPeople_720p60", loaded["clips"])

        gen1_path = EDABK_ROOT / "docs/reports/data/gen1-full90f-results.json"
        if gen1_path.is_file():
            gen1_manifest = [
                {
                    "name": cname,
                    "width": cdata["width"],
                    "height": cdata["height"],
                    "fps": cdata["fps"],
                    "frames": cdata["frames"],
                }
                for cname, cdata in json.loads(gen1_path.read_text(encoding="utf-8"))["clips"].items()
            ]
            self.assertIsNotNone(bm.load_anchor_json(gen1_path, "full_90f", gen1_manifest, require_exact_qps=req_qps))

    def test_resolve_anchor_label_refuses_silent_exact_to_fast_fallback(self):
        configs_fast_only = {"edabk-fast (1T)": [{"qp": 32}]}
        with self.assertRaisesRegex(ValueError, "refusing to silently fall back"):
            bm.resolve_anchor_label(configs_fast_only, ["fast"], "", anchor_provided=True)

        self.assertEqual(
            bm.resolve_anchor_label(configs_fast_only, ["fast"], "", anchor_provided=False),
            "edabk-fast (1T)",
        )
        self.assertEqual(
            bm.resolve_anchor_label({"edabk-exact (1T)": [], "edabk-fast (1T)": []}, ["fast"], "", anchor_provided=True),
            "edabk-exact (1T)",
        )
        self.assertEqual(
            bm.resolve_anchor_label({"edabk-exact-t2x1 (1T)": [], "edabk-fast-t2x1 (1T)": []}, ["exact", "fast"], "-t2x1", anchor_provided=False),
            "edabk-exact-t2x1 (1T)",
        )

    def _create_cli_fixture(self, td_path: Path, dataset_set: str, frames: int):
        dummy_enc = td_path / "EncApp"
        dummy_enc.write_text("#!/bin/sh\nexit 99\n", encoding="utf-8")
        dummy_enc.chmod(0o755)
        dummy_cfg = td_path / "enc.cfg"
        dummy_cfg.write_text("# dummy\n", encoding="utf-8")
        dummy_manifest = td_path / "manifest.json"
        dummy_manifest.write_text(
            json.dumps(
                {
                    dataset_set: [
                        {
                            "name": "FourPeople_720p60",
                            "file": str(td_path / "clip.yuv"),
                            "width": 1280,
                            "height": 720,
                            "fps": 60,
                            "frames": frames,
                        }
                    ]
                }
            ),
            encoding="utf-8",
        )
        return dummy_enc, dummy_cfg, dummy_manifest

    def test_cli_exits_before_encode_when_anchor_lacks_exact_qp(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            dummy_enc, dummy_cfg, dummy_manifest = self._create_cli_fixture(td_path, "full_90f", 90)
            anchor_missing_qp37 = td_path / "anchor.json"
            anchor_missing_qp37.write_text(
                json.dumps(
                    self._make_anchor_doc(
                        [
                            {"qp": qp, "bitrate_kbps": 10000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0}
                            for qp in (22, 27, 32)
                        ]
                    )
                ),
                encoding="utf-8",
            )

            proc = subprocess.run(
                [
                    sys.executable,
                    str(TEST_DIR / "benchmark_edabk.py"),
                    "--manifest", str(dummy_manifest),
                    "--set", "full_90f",
                    "--encoder", str(dummy_enc),
                    "--cfg", str(dummy_cfg),
                    "--no-verify-decode",
                    "--modes", "fast",
                    "--qps", "22,27,32,37",
                    "--anchor-json", str(anchor_missing_qp37),
                ],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertEqual(proc.returncode, 2)
            self.assertIn("Incomplete or mismatched QPs", proc.stderr)

    def test_cli_exits_before_encode_when_x265_bin_missing(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            dummy_enc, dummy_cfg, dummy_manifest = self._create_cli_fixture(td_path, "quick_9f", 9)

            proc = subprocess.run(
                [
                    sys.executable,
                    str(TEST_DIR / "benchmark_edabk.py"),
                    "--manifest", str(dummy_manifest),
                    "--set", "quick_9f",
                    "--encoder", str(dummy_enc),
                    "--cfg", str(dummy_cfg),
                    "--no-verify-decode",
                    "--modes", "fast",
                    "--qps", "32",
                    "--presets", "slow",
                    "--x265-bin", str(td_path / "missing_x265"),
                ],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertEqual(proc.returncode, 2)
            self.assertIn("Missing x265 binary", proc.stderr)

    def test_cli_skips_x265_bin_check_when_no_x265_or_all_reused(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            dummy_enc, dummy_cfg, dummy_manifest = self._create_cli_fixture(td_path, "quick_9f", 9)
            valid_anchor = td_path / "valid_anchor.json"
            valid_anchor.write_text(
                json.dumps(
                    {
                        "dataset_set": "quick_9f",
                        "clips": {
                            "FourPeople_720p60": {
                                "width": 1280,
                                "height": 720,
                                "fps": 60,
                                "frames": 9,
                                "configs": {
                                    "edabk-exact (1T)": [
                                        {
                                            "qp": 32,
                                            "bitrate_kbps": 10000.0,
                                            "y_psnr_db": 40.0,
                                            "yuv_psnr_db": 41.0,
                                        }
                                    ],
                                    "x265-slow (1T)": [
                                        {
                                            "qp": 32,
                                            "x265_info": False,
                                            "x265_runner": "x265-cli",
                                            "x265_recon": True,
                                            "bitrate_kbps": 9800.0,
                                            "y_psnr_db": 39.8,
                                            "yuv_psnr_db": 40.8,
                                        }
                                    ],
                                    "x265-medium (MT)": [
                                        {
                                            "qp": 32,
                                            "x265_info": False,
                                            "x265_runner": "x265-cli",
                                            "x265_recon": True,
                                            "bitrate_kbps": 9900.0,
                                            "y_psnr_db": 39.9,
                                            "yuv_psnr_db": 40.9,
                                        }
                                    ],
                                },
                            }
                        },
                    }
                ),
                encoding="utf-8",
            )

            base_cmd = [
                sys.executable,
                str(TEST_DIR / "benchmark_edabk.py"),
                "--manifest", str(dummy_manifest),
                "--set", "quick_9f",
                "--encoder", str(dummy_enc),
                "--cfg", str(dummy_cfg),
                "--no-verify-decode",
                "--modes", "fast",
                "--qps", "32",
                "--presets", "slow",
                "--x265-bin", str(td_path / "missing_x265"),
            ]

            p_no_x265 = subprocess.run(base_cmd + ["--no-x265"], capture_output=True, text=True, timeout=15)
            self.assertNotEqual(p_no_x265.returncode, 2)
            self.assertNotIn("Missing x265 binary", p_no_x265.stderr)
            self.assertIn("rc=99", p_no_x265.stderr)

            p_reused = subprocess.run(
                base_cmd + ["--anchor-json", str(valid_anchor)],
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.assertNotEqual(p_reused.returncode, 2)
            self.assertNotIn("Missing x265 binary", p_reused.stderr)
            self.assertIn("rc=99", p_reused.stderr)

    def test_parse_bench_stats_rmd_candidates_backwards_compatible(self):
        legacy = (
            "BenchStats: CTUs=10 TU_calls=100 TU_calls/CTU=10.00 max_TU_calls/CTU=20 "
            "RDOQ_calls=50 RDOQ_calls/CTU=5.00 CABAC_est_calls=0 CABAC_est_calls/CTU=0.00 "
            "CABAC_estBit_calls=0 CABAC_estBit_calls/CTU=0.00 RMD_calls=100 RMD_calls/CTU=10.00 "
            "max_RMD_calls/CTU=341 SATD_samples=160000 SATD_samples/CTU=16000.00 "
            "max_SATD_samples/CTU=245760 TU_samples=6400 TU_samples/CTU=640.00 "
            "max_TU_samples/CTU=1024 TU_4x4=40 TU_8x8=30 TU_16x16=20 TU_32x32=10 "
            "max_TU_4x4/CTU=8 max_TU_8x8/CTU=6 max_TU_16x16/CTU=4 max_TU_32x32/CTU=2\n"
        )
        r_old = bm.parse_bench_stats(legacy)
        self.assertIsNotNone(r_old)
        self.assertNotIn("rmd_candidates_per_pu", r_old)

        extended = legacy.strip() + " RMD_cands/PU=11.25 max_RMD_cands/PU=12\n"
        r_new = bm.parse_bench_stats(extended)
        self.assertIsNotNone(r_new)
        self.assertAlmostEqual(r_new["rmd_candidates_per_pu"], 11.25)
        self.assertEqual(r_new["max_rmd_candidates_per_pu"], 12)

        self.assertNotIn("late_satd_per_ctu", r_new)
        stages = bm.parse_bench_stats(
            extended.strip() + " Stage1_SATD/CTU=15000 max_Stage1_SATD/CTU=20000"
            " Late_SATD/CTU=1000 max_Late_SATD/CTU=2048 Pre_PUs/CTU=10 Used_PUs/CTU=8"
            " Wasted_SATD/CTU=112 MPM0_miss_pct=2.50"
        )
        self.assertEqual(stages["stage1_satd_per_ctu"] + stages["late_satd_per_ctu"],
                         stages["satd_samples_per_ctu"])
        self.assertEqual(stages["max_late_satd_per_ctu"], 2048)
        self.assertEqual(stages["wasted_satd_per_ctu"], 112)
        self.assertEqual(stages["mpm0_miss_pct"], 2.5)

    def test_compute_bdrate_vs_anchor_x265_medium(self):
        configs = {
            "x265-medium (1T)": [
                {"qp": 22, "bitrate_kbps": 1000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0},
                {"qp": 27, "bitrate_kbps": 500.0, "y_psnr_db": 38.0, "yuv_psnr_db": 39.0},
                {"qp": 32, "bitrate_kbps": 250.0, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
                {"qp": 37, "bitrate_kbps": 125.0, "y_psnr_db": 34.0, "yuv_psnr_db": 35.0},
            ],
            "edabk-fast (1T)": [
                {"qp": 22, "bitrate_kbps": 900.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0},
                {"qp": 27, "bitrate_kbps": 450.0, "y_psnr_db": 38.0, "yuv_psnr_db": 39.0},
                {"qp": 32, "bitrate_kbps": 225.0, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
                {"qp": 37, "bitrate_kbps": 112.5, "y_psnr_db": 34.0, "yuv_psnr_db": 35.0},
            ],
            "x265-medium (MT)": [
                {"qp": 32, "bitrate_kbps": 250.0, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
            ],
        }
        res = bm.compute_bdrate_vs_anchor(configs, "x265-medium (1T)")
        self.assertIn("edabk-fast (1T)", res)
        self.assertNotIn("x265-medium (1T)", res)
        self.assertNotIn("x265-medium (MT)", res)
        self.assertAlmostEqual(res["edabk-fast (1T)"]["bd_rate_y_pct"], -10.0, places=2)
        self.assertAlmostEqual(res["edabk-fast (1T)"]["bd_rate_yuv_pct"], -10.0, places=2)

    def test_bjontegaard_bdrate_duplicate_psnr_returns_none(self):
        rates = [1000.0, 500.0, 250.0, 125.0]
        dup_psnr = [40.0, 38.0, 38.0, 34.0]
        ok_psnr = [40.0, 38.0, 36.0, 34.0]
        self.assertIsNone(bm.bjontegaard_bdrate(rates, dup_psnr, rates, ok_psnr))
        self.assertIsNone(bm.bjontegaard_bdrate(rates, ok_psnr, rates, dup_psnr))

        configs = {
            "x265-medium (1T)": [
                {"qp": qp, "bitrate_kbps": r, "y_psnr_db": p, "yuv_psnr_db": p + 1.0}
                for qp, r, p in zip([22, 27, 32, 37], rates, dup_psnr)
            ],
            "edabk-fast (1T)": [
                {"qp": qp, "bitrate_kbps": r * 0.9, "y_psnr_db": p, "yuv_psnr_db": p + 1.0}
                for qp, r, p in zip([22, 27, 32, 37], rates, ok_psnr)
            ],
        }
        res = bm.compute_bdrate_vs_anchor(configs, "x265-medium (1T)")
        self.assertIsNone(res["edabk-fast (1T)"]["bd_rate_y_pct"])
        self.assertIsNone(res["edabk-fast (1T)"]["bd_rate_yuv_pct"])

    def test_compute_bdrate_vs_anchor_unrounded_precision(self):
        configs = {
            "x265-medium (1T)": [
                {"qp": 22, "bitrate_kbps": 1000.0, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0},
                {"qp": 27, "bitrate_kbps": 500.0, "y_psnr_db": 38.0, "yuv_psnr_db": 39.0},
                {"qp": 32, "bitrate_kbps": 250.0, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
                {"qp": 37, "bitrate_kbps": 125.0, "y_psnr_db": 34.0, "yuv_psnr_db": 35.0},
            ],
            "edabk-fast (1T)": [
                {"qp": 22, "bitrate_kbps": 987.654, "y_psnr_db": 40.0, "yuv_psnr_db": 41.0},
                {"qp": 27, "bitrate_kbps": 493.827, "y_psnr_db": 38.0, "yuv_psnr_db": 39.0},
                {"qp": 32, "bitrate_kbps": 246.9135, "y_psnr_db": 36.0, "yuv_psnr_db": 37.0},
                {"qp": 37, "bitrate_kbps": 123.45675, "y_psnr_db": 34.0, "yuv_psnr_db": 35.0},
            ],
        }
        raw = bm.compute_bdrate_vs_anchor(configs, "x265-medium (1T)", round_digits=None)
        rnd = bm.compute_bdrate_vs_anchor(configs, "x265-medium (1T)")
        self.assertAlmostEqual(raw["edabk-fast (1T)"]["bd_rate_y_pct"], -1.2346, places=4)
        self.assertNotEqual(raw["edabk-fast (1T)"]["bd_rate_y_pct"], rnd["edabk-fast (1T)"]["bd_rate_y_pct"])
        self.assertEqual(rnd["edabk-fast (1T)"]["bd_rate_y_pct"], -1.23)

    def test_summarize_bdrate_accum_independent_metrics(self):
        accum = {}
        bm.accumulate_bdrate(accum, "cfg_a", 1.50, None)
        bm.accumulate_bdrate(accum, "cfg_a", -0.50, -2.00)
        bm.accumulate_bdrate(accum, "cfg_yuv_only", None, -1.25)

        summary = bm.summarize_bdrate_accum(accum)
        self.assertEqual(summary["cfg_a"]["avg_bd_rate_y_pct"], 0.50)
        self.assertEqual(summary["cfg_a"]["valid_clips_y"], 2)
        self.assertEqual(summary["cfg_a"]["avg_bd_rate_yuv_pct"], -2.00)
        self.assertEqual(summary["cfg_a"]["valid_clips_yuv"], 1)

        self.assertIsNone(summary["cfg_yuv_only"]["avg_bd_rate_y_pct"])
        self.assertEqual(summary["cfg_yuv_only"]["valid_clips_y"], 0)
        self.assertEqual(summary["cfg_yuv_only"]["avg_bd_rate_yuv_pct"], -1.25)
        self.assertEqual(summary["cfg_yuv_only"]["valid_clips_yuv"], 1)

    def _make_rd_runs(self, scale: float, y_psnrs=None, yuv_psnrs=None, extra=None):
        y_vals = y_psnrs if y_psnrs is not None else [40.0, 38.0, 36.0, 34.0]
        yuv_vals = yuv_psnrs if yuv_psnrs is not None else [41.0, 39.0, 37.0, 35.0]
        base_rates = [1000.0, 500.0, 250.0, 125.0]
        runs = []
        for qp, rate, py, pyuv in zip((22, 27, 32, 37), base_rates, y_vals, yuv_vals):
            row = {
                "qp": qp,
                "fps": 1.5,
                "peak_mib": 20.0,
                "bitrate_kbps": rate * scale,
                "y_psnr_db": py,
                "yuv_psnr_db": pyuv,
            }
            if extra:
                row.update(extra)
            runs.append(row)
        return runs

    def test_merge_clip_profile_result_computes_x265m_for_all_tile_profiles(self):
        cname = "FourPeople_720p60"
        prof0 = {
            "dataset_set": "full_90f",
            "git_commit": "abc1234",
            "compiler": "g++ 15.2.0",
            "modes": ["fast"],
            "qps": [22, 27, 32, 37],
            "x265_info": bm.X265_INFO_ENABLED,
            "x265_runner": bm.X265_RUNNER,
            "x265_recon": bm.X265_WRITE_RECON,
            "clips": {
                cname: {
                    "anchor_label": "edabk-exact (1T)",
                    "configs": {
                        "edabk-exact (1T)": self._make_rd_runs(1.0),
                        "x265-medium (1T)": self._make_rd_runs(1.05, extra=bm.X265_REUSE_CHECKS),
                        "edabk-fast (1T)": self._make_rd_runs(1.02),
                    },
                    "bdrate_vs_edabk": {
                        "edabk-fast (1T)": {"bd_rate_y_pct": 2.0, "bd_rate_yuv_pct": 2.0},
                    },
                    "reused_configs": ["edabk-exact (1T)", "x265-medium (1T)"],
                }
            },
        }
        prof1 = {
            "clips": {
                cname: {
                    "anchor_label": "edabk-exact (1T)",
                    "configs": {
                        "edabk-exact (1T)": self._make_rd_runs(1.0),
                        "edabk-fast-t2x1-lf0 (1T)": self._make_rd_runs(1.03),
                    },
                    "bdrate_vs_edabk": {
                        "edabk-fast-t2x1-lf0 (1T)": {"bd_rate_y_pct": 3.0, "bd_rate_yuv_pct": 3.0},
                    },
                    "reused_configs": ["edabk-exact (1T)"],
                }
            }
        }
        prof2 = {
            "clips": {
                cname: {
                    "anchor_label": "edabk-exact (1T)",
                    "configs": {
                        "edabk-exact (1T)": self._make_rd_runs(1.0),
                        "edabk-fast-t2x2-lf0 (1T)": self._make_rd_runs(1.04),
                    },
                    "bdrate_vs_edabk": {
                        "edabk-fast-t2x2-lf0 (1T)": {"bd_rate_y_pct": 4.0, "bd_rate_yuv_pct": 4.0},
                    },
                    "reused_configs": ["edabk-exact (1T)"],
                }
            }
        }

        tile_configs = ["1x1", "2x1-lf0", "2x2-lf0"]
        merged = bm.merge_clip_profile_result(None, prof0, cname, tile_configs, "1x1")
        merged = bm.merge_clip_profile_result(merged, prof1, cname, tile_configs, "2x1-lf0")
        merged = bm.merge_clip_profile_result(merged, prof2, cname, tile_configs, "2x2-lf0")

        bd_x = merged["clips"][cname]["bdrate_vs_x265_medium"]
        self.assertEqual(merged["tile_configs"], tile_configs)
        for lbl in ("edabk-exact (1T)", "edabk-fast (1T)", "edabk-fast-t2x1-lf0 (1T)", "edabk-fast-t2x2-lf0 (1T)"):
            self.assertIn(lbl, bd_x)
            self.assertIsNotNone(bd_x[lbl]["bd_rate_y_pct"])
            self.assertIsNotNone(bd_x[lbl]["bd_rate_yuv_pct"])
        self.assertAlmostEqual(bd_x["edabk-fast-t2x1-lf0 (1T)"]["bd_rate_y_pct"], (1.03 / 1.05 - 1.0) * 100.0, places=2)
        self.assertAlmostEqual(bd_x["edabk-fast-t2x2-lf0 (1T)"]["bd_rate_y_pct"], (1.04 / 1.05 - 1.0) * 100.0, places=2)

        bad_prof = {"clips": {cname: {"anchor_label": "wrong", "configs": {}}}}
        with self.assertRaisesRegex(ValueError, "Inconsistent anchor_label"):
            bm.merge_clip_profile_result(merged, bad_prof, cname, tile_configs, "2x2-lf1")

    def test_aggregate_full90f_clips_unrounded_and_independent(self):
        def make_clip(cname, fast_scale, yuv_psnrs=None, poisoned_rounded_bd=None):
            bdr_stub = {}
            if poisoned_rounded_bd is not None:
                bdr_stub["edabk-fast (1T)"] = {"bd_rate_y_pct": poisoned_rounded_bd, "bd_rate_yuv_pct": poisoned_rounded_bd}
            return (
                cname,
                {
                    "modes": ["fast"],
                    "tile_configs": ["1x1", "2x1-lf0"],
                    "qps": [22, 27, 32, 37],
                    "x265_info": False,
                    "x265_runner": bm.X265_RUNNER,
                    "x265_recon": True,
                    "clips": {
                        cname: {
                            "anchor_label": "edabk-exact (1T)",
                            "configs": {
                                "edabk-exact (1T)": self._make_rd_runs(1.0),
                                "x265-medium (1T)": self._make_rd_runs(1.05),
                                "edabk-fast (1T)": self._make_rd_runs(fast_scale, yuv_psnrs=yuv_psnrs),
                                "edabk-fast-t2x1-lf0 (1T)": self._make_rd_runs(fast_scale + 0.01),
                            },
                            "bdrate_vs_edabk": bdr_stub,
                            "bdrate_vs_x265_medium": bdr_stub,
                            "reused_configs": ["edabk-exact (1T)", "x265-medium (1T)"],
                        }
                    },
                },
                ["env=ok"],
            )

        c1 = make_clip("FourPeople_720p60", 1.01004, yuv_psnrs=[41.0, 39.0, 39.0, 35.0], poisoned_rounded_bd=99.99)
        c2 = make_clip("KristenAndSara_720p60", 1.01014, poisoned_rounded_bd=-99.99)
        # Check the rounding drift premise:
        #   raw clip1 vs exact = +1.004%, raw clip2 vs exact = +1.014%, avg = +1.009% -> +1.01%
        #   pre-rounded: 1.00 and 1.01, avg = 1.005 -> round(1.005, 2) = 1.00 (different from 1.01).
        self.assertEqual(round((round(1.004, 2) + round(1.014, 2)) / 2.0, 2), 1.0)
        self.assertEqual(round((1.004 + 1.014) / 2.0, 2), 1.01)

        merged, md_lines = bm.aggregate_full90f_clips([c1, c2], "deadbeef1234567")
        avg_e = merged["summary"]["avg_bdrate_vs_edabk"]
        avg_x = merged["summary"]["avg_bdrate_vs_x265_medium"]

        # Unrounded recomputation overrides poisoned pre-rounded JSON fields.
        self.assertEqual(avg_e["edabk-fast (1T)"]["avg_bd_rate_y_pct"], 1.01)
        self.assertEqual(avg_e["edabk-fast (1T)"]["valid_clips_y"], 2)
        self.assertEqual(avg_e["edabk-fast (1T)"]["valid_clips_yuv"], 1)
        self.assertAlmostEqual(avg_e["edabk-fast (1T)"]["avg_bd_rate_yuv_pct"], 1.01, places=2)

        self.assertIn("edabk-fast-t2x1-lf0 (1T)", avg_x)
        self.assertEqual(avg_x["edabk-fast (1T)"]["valid_clips_y"], 2)
        self.assertEqual(avg_x["edabk-fast (1T)"]["valid_clips_yuv"], 1)
        expected_x_y = round((((1.01004 / 1.05) - 1.0) * 100.0 + ((1.01014 / 1.05) - 1.0) * 100.0) / 2.0, 2)
        self.assertEqual(avg_x["edabk-fast (1T)"]["avg_bd_rate_y_pct"], expected_x_y)
        self.assertIn("edabk-fast-t2x1-lf0 (1T)", merged["clips"]["FourPeople_720p60"]["bdrate_vs_x265_medium"])
        self.assertIn("## Average BD-rate vs x265-medium (1T)", md_lines)
        self.assertIn("Clips (Y/YUV)", "\n".join(md_lines))

    @unittest.skipUnless(shutil.which("ffmpeg"), "requires ffmpeg")
    def test_psnr_ignores_unencoded_tail(self):
        with tempfile.TemporaryDirectory() as td:
            orig, rec = Path(td) / "orig.yuv", Path(td) / "rec.yuv"
            n = 64 * 64 * 3 // 2
            rec.write_bytes(bytes([100]) * n)
            orig.write_bytes(bytes([99]) * n + bytes([230]) * n)
            for value in bm.compute_psnr(orig, rec, 64, 64):
                self.assertAlmostEqual(value, 48.130804, places=4)

    def test_report_shows_actual_qp_when_32_absent(self):
        label = "edabk-fast (1T)"
        clip = {"anchor_label": label, "configs": {label: self._make_rd_runs(1.0)[:1]}}
        data = {"modes": ["fast"], "qps": [22], "clips": {"sample": clip}}
        _, md = bm.aggregate_full90f_clips([("sample", data, [])], "abc1234")
        self.assertIn("| `sample` | `edabk-fast (1T)` | 22 |", "\n".join(md))

    def test_extra_args_rejects_managed_flags_allows_tile_wpp_slice_tools(self):
        with tempfile.TemporaryDirectory() as td:
            dummy_enc, dummy_cfg, dummy_manifest = self._create_cli_fixture(Path(td), "quick_9f", 9)
            base_cmd = [
                sys.executable,
                str(TEST_DIR / "benchmark_edabk.py"),
                "--manifest", str(dummy_manifest),
                "--set", "quick_9f",
                "--encoder", str(dummy_enc),
                "--cfg", str(dummy_cfg),
                "--no-x265",
                "--no-verify-decode",
                "--modes", "fast",
                "--qps", "32",
            ]
            bad_cases = (
                "-c other.cfg",
                "-fs 1",
                "--FramesToBeEncoded=3",
                "--InputFile other.yuv",
                "-q 22",
                "-Q 22",
                "-q=22",
                "-q22",
                "--qp 22",
                "--QP=22",
                "--mode=exact",
                "--Mode fast",
                "-m exact",
                "-m=exact",
                "--NumTileColumnsMinus1=1 --qp=27",
                "--SAO=0 --mode=exact",
            )
            for extra in bad_cases:
                with self.subTest(extra_args=extra):
                    p = subprocess.run(base_cmd + [f"--extra-args={extra}"], capture_output=True, text=True, timeout=15)
                    self.assertEqual(p.returncode, 2, msg=f"stderr={p.stderr}")
                    self.assertIn("ERROR:", p.stderr)
                    self.assertNotIn("rc=99", p.stderr)

            valid_extra = (
                "--NumTileColumnsMinus1=1 --LFCrossTileBoundaryFlag=0 "
                "--WaveFrontSynchro=1 --SliceMode=1 --SliceArgument=4 --SAO=0 --TransformSkip=0"
            )
            p_ok = subprocess.run(base_cmd + [f"--extra-args={valid_extra}"], capture_output=True, text=True, timeout=15)
            self.assertNotEqual(p_ok.returncode, 2, msg=f"stderr={p_ok.stderr}")
            self.assertIn("rc=99", p_ok.stderr)

    def test_cli_preflight_rejects_invalid_qps_missing_decoder_and_wrong_input_hash(self):
        with tempfile.TemporaryDirectory() as td:
            enc, cfg, dummy_manifest = self._create_cli_fixture(Path(td), "quick_9f", 9)
            cmd = [sys.executable, str(TEST_DIR / "benchmark_edabk.py"), "--manifest", str(dummy_manifest),
                   "--set", "quick_9f", "--encoder", str(enc), "--cfg", str(cfg), "--no-x265"]
            cases = [
                (["--hm-decoder", ""], "--hm-decoder"),
                (["--no-verify-decode", "--qps", "32,32"], "--qps"),
                (["--no-verify-decode", "--qps", "52"], "--qps"),
                (["--no-verify-decode", "--qps", "22,foo"], "integers"),
                (["--no-verify-decode", "--stats-qps", "51"], "--stats-qps"),
            ]
            for args, diagnostic in cases:
                with self.subTest(args=args):
                    p = subprocess.run(cmd + args, capture_output=True, text=True, timeout=15)
                    self.assertEqual(p.returncode, 2)
                    self.assertIn(diagnostic, p.stderr)

            doc = json.loads(dummy_manifest.read_text())
            doc["quick_9f"][0]["sha256"] = "0" * 64
            (Path(td) / "clip.yuv").write_bytes(b"wrong input")
            dummy_manifest.write_text(json.dumps(doc))
            p = subprocess.run(cmd + ["--no-verify-decode"], capture_output=True, text=True, timeout=15)
            self.assertEqual(p.returncode, 2)
            self.assertIn("sha256 mismatch", p.stderr)

    def test_compute_bdrate_vs_anchor_independent_metric_validation(self):
        # Case A: test config has invalid yuv_psnr_db (NaN, None, missing), valid y_psnr_db
        for bad_kind in ("nan", "none", "missing"):
            with self.subTest(bad_yuv=bad_kind):
                test_runs = self._make_rd_runs(0.9)
                if bad_kind == "nan":
                    test_runs[1]["yuv_psnr_db"] = float("nan")
                elif bad_kind == "none":
                    test_runs[1]["yuv_psnr_db"] = None
                else:
                    del test_runs[1]["yuv_psnr_db"]
                configs = {
                    "edabk-exact (1T)": self._make_rd_runs(1.0),
                    "edabk-fast (1T)": test_runs,
                }
                res = bm.compute_bdrate_vs_anchor(configs, "edabk-exact (1T)")
                self.assertIn("edabk-fast (1T)", res)
                self.assertAlmostEqual(res["edabk-fast (1T)"]["bd_rate_y_pct"], -10.0, places=2)
                self.assertIsNone(res["edabk-fast (1T)"]["bd_rate_yuv_pct"])

        # Case B: test config has invalid y_psnr_db (inf), valid yuv_psnr_db
        inf_y_runs = self._make_rd_runs(0.9)
        inf_y_runs[2]["y_psnr_db"] = float("inf")
        res_b = bm.compute_bdrate_vs_anchor(
            {"edabk-exact (1T)": self._make_rd_runs(1.0), "edabk-fast (1T)": inf_y_runs},
            "edabk-exact (1T)",
        )
        self.assertIn("edabk-fast (1T)", res_b)
        self.assertIsNone(res_b["edabk-fast (1T)"]["bd_rate_y_pct"])
        self.assertAlmostEqual(res_b["edabk-fast (1T)"]["bd_rate_yuv_pct"], -10.0, places=2)

        # Case C: anchor has invalid yuv_psnr_db (NaN) on 1 QP, valid y_psnr_db
        anc_nan_yuv = self._make_rd_runs(1.0)
        anc_nan_yuv[0]["yuv_psnr_db"] = float("nan")
        res_c = bm.compute_bdrate_vs_anchor(
            {"edabk-exact (1T)": anc_nan_yuv, "edabk-fast (1T)": self._make_rd_runs(0.9)},
            "edabk-exact (1T)",
        )
        self.assertIn("edabk-fast (1T)", res_c)
        self.assertAlmostEqual(res_c["edabk-fast (1T)"]["bd_rate_y_pct"], -10.0, places=2)
        self.assertIsNone(res_c["edabk-fast (1T)"]["bd_rate_yuv_pct"])

        # Case D: local compute_bdrate_vs_anchor matches CI aggregate_full90f_clips
        cname = "FourPeople_720p60"
        nan_yuv_runs = self._make_rd_runs(0.9)
        nan_yuv_runs[1]["yuv_psnr_db"] = float("nan")
        clip_entry = (
            cname,
            {
                "modes": ["exact", "fast"],
                "tile_configs": ["1x1"],
                "qps": [22, 27, 32, 37],
                "clips": {
                    cname: {
                        "anchor_label": "edabk-exact (1T)",
                        "configs": {
                            "edabk-exact (1T)": self._make_rd_runs(1.0),
                            "edabk-fast (1T)": nan_yuv_runs,
                        },
                        "bdrate_vs_edabk": {},
                    }
                },
            },
            [],
        )
        merged, _ = bm.aggregate_full90f_clips([clip_entry], "abc1234567")
        clip_bd = merged["clips"][cname]["bdrate_vs_edabk"]["edabk-fast (1T)"]
        avg_bd = merged["summary"]["avg_bdrate_vs_edabk"]["edabk-fast (1T)"]
        self.assertAlmostEqual(clip_bd["bd_rate_y_pct"], -10.0, places=2)
        self.assertIsNone(clip_bd["bd_rate_yuv_pct"])
        self.assertAlmostEqual(avg_bd["avg_bd_rate_y_pct"], -10.0, places=2)
        self.assertIsNone(avg_bd["avg_bd_rate_yuv_pct"])
        self.assertEqual(avg_bd["valid_clips_y"], 1)
        self.assertEqual(avg_bd["valid_clips_yuv"], 0)

    def test_parse_bench_stats_cabac_and_tiles_backwards_compatible(self):
        legacy = (
            "BenchStats: CTUs=10 TU_calls=100 TU_calls/CTU=10.00 max_TU_calls/CTU=20 "
            "RDOQ_calls=50 RDOQ_calls/CTU=5.00 CABAC_est_calls=0 CABAC_est_calls/CTU=0.00 "
            "CABAC_estBit_calls=0 CABAC_estBit_calls/CTU=0.00 RMD_calls=100 RMD_calls/CTU=10.00 "
            "max_RMD_calls/CTU=341 SATD_samples=160000 SATD_samples/CTU=16000.00 "
            "max_SATD_samples/CTU=245760 TU_samples=6400 TU_samples/CTU=640.00 "
            "max_TU_samples/CTU=1024 TU_4x4=40 TU_8x8=30 TU_16x16=20 TU_32x32=10 "
            "max_TU_4x4/CTU=8 max_TU_8x8/CTU=6 max_TU_16x16/CTU=4 max_TU_32x32/CTU=2\n"
        )
        r_old = bm.parse_bench_stats(legacy)
        self.assertIsNotNone(r_old)
        self.assertNotIn("cabac_bins_per_ctu", r_old)
        self.assertNotIn("tiles", r_old)

        extended = (
            legacy.strip()
            + " CABAC_ctx_bins/CTU=500.50 max_CABAC_ctx_bins/CTU=900"
            + " CABAC_ep_bins/CTU=200.25 max_CABAC_ep_bins/CTU=400"
            + " CABAC_trm_bins/CTU=1.00 CABAC_bins/CTU=701.75 max_CABAC_bins/CTU=1200"
            + " CABAC_bytes/CTU=64.50 max_CABAC_bytes/CTU=128"
            + " Tiles=2 Tile_TU_imbalance=1.345 Tile_SATD_imbalance=1.050 Tile_bins_imbalance=1.420\n"
        )
        r_new = bm.parse_bench_stats(extended)
        self.assertAlmostEqual(r_new["cabac_ctx_bins_per_ctu"], 500.50)
        self.assertEqual(r_new["max_cabac_ctx_bins_per_ctu"], 900)
        self.assertAlmostEqual(r_new["cabac_ep_bins_per_ctu"], 200.25)
        self.assertEqual(r_new["max_cabac_ep_bins_per_ctu"], 400)
        self.assertAlmostEqual(r_new["cabac_trm_bins_per_ctu"], 1.00)
        self.assertAlmostEqual(r_new["cabac_bins_per_ctu"], 701.75)
        self.assertEqual(r_new["max_cabac_bins_per_ctu"], 1200)
        self.assertAlmostEqual(r_new["cabac_bytes_per_ctu"], 64.50)
        self.assertEqual(r_new["max_cabac_bytes_per_ctu"], 128)
        self.assertEqual(r_new["tiles"], 2)
        self.assertAlmostEqual(r_new["tile_tu_imbalance"], 1.345)
        self.assertAlmostEqual(r_new["tile_satd_imbalance"], 1.050)
        self.assertAlmostEqual(r_new["tile_bins_imbalance"], 1.420)

    def test_compute_ssim_and_bdrate_ssim(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            w, h = 64, 64
            frame_bytes = w * h * 3 // 2
            orig = p / "orig.yuv"
            rec = p / "rec.yuv"
            data_orig = bytes((i * 13 + 7) % 256 for i in range(frame_bytes))
            data_rec = bytes((b + 1) if (i % 17 == 0 and b < 255) else b for i, b in enumerate(data_orig))
            orig.write_bytes(data_orig)
            rec.write_bytes(data_rec)
            ssim_same = bm.compute_ssim(orig, orig, w, h)
            ssim_diff = bm.compute_ssim(orig, rec, w, h)
            self.assertIsNotNone(ssim_same)
            self.assertAlmostEqual(ssim_same, 1.0, places=5)
            self.assertIsNotNone(ssim_diff)
            self.assertTrue(0.0 < ssim_diff < 1.0)

        # Without ssim field, bd_rate_ssim_pct is cleanly omitted (including through round_bdrate_map).
        no_ssim = {
            "a": self._make_rd_runs(1.0),
            "b": self._make_rd_runs(0.9),
        }
        res_no = bm.compute_bdrate_vs_anchor(no_ssim, "a")
        self.assertNotIn("bd_rate_ssim_pct", res_no["b"])
        raw_no = bm.compute_bdrate_vs_anchor(no_ssim, "a", round_digits=None)
        rnd_no = bm.round_bdrate_map(raw_no)
        self.assertNotIn("bd_rate_ssim_pct", rnd_no["b"])

        # With valid ssim in (0, 1), bd_rate_ssim_pct is preserved and rounded through round_bdrate_map.
        with_ssim_a = self._make_rd_runs(1.0)
        with_ssim_b = self._make_rd_runs(0.9)
        with_ssim_b_unrounded = self._make_rd_runs(0.89874)
        for r, sv in zip(with_ssim_a, (0.99, 0.98, 0.96, 0.92)):
            r["ssim"] = sv
        for r, sv in zip(with_ssim_b, (0.99, 0.98, 0.96, 0.92)):
            r["ssim"] = sv
        for r, sv in zip(with_ssim_b_unrounded, (0.99, 0.98, 0.96, 0.92)):
            r["ssim"] = sv
        res_yes = bm.compute_bdrate_vs_anchor({"a": with_ssim_a, "b": with_ssim_b}, "a")
        self.assertIn("bd_rate_ssim_pct", res_yes["b"])
        self.assertAlmostEqual(res_yes["b"]["bd_rate_ssim_pct"], -10.0, places=2)

        raw_yes = bm.compute_bdrate_vs_anchor({"a": with_ssim_a, "b": with_ssim_b_unrounded}, "a", round_digits=None)
        rnd_yes = bm.round_bdrate_map(raw_yes)
        self.assertIn("bd_rate_ssim_pct", rnd_yes["b"])
        self.assertEqual(rnd_yes["b"]["bd_rate_ssim_pct"], -10.13)

        # accumulate_bdrate + summarize_bdrate_accum emit avg_bd_rate_ssim_pct only when provided.
        accum = {}
        bm.accumulate_bdrate(accum, "with_ssim", -10.0, -10.0, -10.126)
        bm.accumulate_bdrate(accum, "with_ssim", -8.0, -8.0, -7.874)
        bm.accumulate_bdrate(accum, "without_ssim", 1.0, 2.0, None)
        summary = bm.summarize_bdrate_accum(accum)
        self.assertEqual(summary["with_ssim"]["avg_bd_rate_ssim_pct"], -9.0)
        self.assertEqual(summary["with_ssim"]["valid_clips_ssim"], 2)
        self.assertNotIn("avg_bd_rate_ssim_pct", summary["without_ssim"])
        self.assertNotIn("valid_clips_ssim", summary["without_ssim"])

    def test_cli_accepts_4k_evaluation_set(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            dummy_enc = td_path / "enc"
            dummy_enc.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            dummy_enc.chmod(0o755)
            dummy_cfg = td_path / "cfg.cfg"
            dummy_cfg.write_text("QP : 32\n", encoding="utf-8")
            dummy_manifest = td_path / "manifest.json"
            dummy_manifest.write_text(json.dumps({"4k_evaluation": []}), encoding="utf-8")
            proc = subprocess.run(
                [
                    sys.executable, str(bm.EDABK_ROOT / "test/benchmark_edabk.py"),
                    "--manifest", str(dummy_manifest),
                    "--set", "4k_evaluation",
                    "--encoder", str(dummy_enc),
                    "--cfg", str(dummy_cfg),
                    "--no-verify-decode",
                    "--no-x265",
                ],
                capture_output=True, text=True, timeout=15,
            )
            # Parser accepted 4k_evaluation; empty list triggers "No clips selected." (not argparse invalid choice).
            self.assertEqual(proc.returncode, 2)
            self.assertIn("No clips selected.", proc.stderr)

    def test_compute_psnr_raises_when_summary_missing(self):
        fake_proc = subprocess.CompletedProcess(args=["ffmpeg"], returncode=0, stdout="", stderr="no summary here\n")
        with mock.patch.object(bm.subprocess, "run", return_value=fake_proc):
            with self.assertRaises(RuntimeError):
                bm.compute_psnr(Path("orig.yuv"), Path("rec.yuv"), 64, 64)

    def test_benchmark_tempdir_blocks_path_traversal_and_forces_fs0(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            outside = td_path / "outside_sentinel"
            outside.mkdir()
            sentinel_file = outside / "keep.txt"
            sentinel_file.write_text("KEEP", encoding="utf-8")

            run_root = td_path / "work_root"
            run_root.mkdir()
            yuv = run_root / "clip.yuv"
            w, h, frames = 64, 64, 1
            yuv.write_bytes(bytes([128]) * (w * h * 3 // 2))
            cfg = run_root / "cfg.cfg"
            cfg.write_text("QP : 32\n", encoding="utf-8")
            manifest = run_root / "manifest.json"
            manifest.write_text(
                json.dumps({
                    "quick_9f": [{
                        "name": "../../outside_sentinel",
                        "file": str(yuv),
                        "width": w,
                        "height": h,
                        "fps": 30,
                        "frames": frames,
                    }]
                }),
                encoding="utf-8",
            )
            recorded_cmd = []
            dummy_enc = run_root / "EncApp"
            dummy_enc.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            dummy_enc.chmod(0o755)
            json_out = run_root / "out.json"

            def fake_run_timed(cmd, cwd):
                recorded_cmd.append([str(c) for c in cmd])
                b_idx = cmd.index("-b") + 1
                o_idx = cmd.index("-o") + 1
                Path(cmd[b_idx]).write_bytes(b"\x00\x00\x00\x01\x26\x01")
                if str(cmd[o_idx]):
                    Path(cmd[o_idx]).write_bytes(yuv.read_bytes())
                return 0.01, 1.0, ""

            with mock.patch.object(bm, "run_timed", side_effect=fake_run_timed), \
                 mock.patch.object(bm, "compute_psnr", return_value=(40.0, 41.0)), \
                 mock.patch.object(bm, "compute_ssim", return_value=0.98), \
                 mock.patch.object(sys, "argv", [
                     "benchmark_edabk.py",
                     "--manifest", str(manifest),
                     "--set", "quick_9f",
                     "--encoder", str(dummy_enc),
                     "--cfg", str(cfg),
                     "--modes", "fast",
                     "--qps", "32",
                     "--config-suffix", "/../../outside_sentinel",
                     "--no-x265",
                     "--no-verify-decode",
                     "--json-out", str(json_out),
                 ]):
                rc = bm.main()

            self.assertEqual(rc, 0)
            self.assertTrue(sentinel_file.is_file())
            self.assertEqual(sentinel_file.read_text(encoding="utf-8"), "KEEP")
            # Warm-up + measured run both enforce -fs 0 right after -c.
            self.assertEqual(len(recorded_cmd), 2)
            for cmd in recorded_cmd:
                c_idx = cmd.index("-c")
                self.assertEqual(cmd[c_idx + 2], "-fs")
                self.assertEqual(cmd[c_idx + 3], "0")

    def test_bjontegaard_bdrate_pchip_exact_shift_and_five_points(self):
        psnrs4 = [34.0, 36.2, 38.5, 41.0]
        rates4 = [1000.0, 2200.0, 5100.0, 12500.0]
        self.assertAlmostEqual(bm.bjontegaard_bdrate(rates4, psnrs4, rates4, psnrs4), 0.0, places=9)
        self.assertAlmostEqual(
            bm.bjontegaard_bdrate(rates4, psnrs4, [r * 0.90 for r in rates4], psnrs4),
            -10.0,
            places=9,
        )
        self.assertAlmostEqual(
            bm.bjontegaard_bdrate(rates4, psnrs4, [r * 1.05 for r in rates4], psnrs4),
            5.0,
            places=9,
        )

        # Five-point curves are supported natively with PCHIP.
        psnrs5 = [32.0, 34.0, 36.2, 38.5, 41.0]
        rates5 = [500.0, 1000.0, 2200.0, 5100.0, 12500.0]
        self.assertAlmostEqual(
            bm.bjontegaard_bdrate(rates5, psnrs5, [r * 0.92 for r in rates5], psnrs5),
            -8.0,
            places=9,
        )

    def test_bjontegaard_bdrate_pchip_sharp_knee_monotonic_and_edges(self):
        # Sharp-knee, non-uniform PSNR spacing (similar to UVG Beauty) where global cubic overshoots.
        psnr_a = [32.2, 33.1, 33.4, 38.8]
        rate_a = [3000.0, 8000.0, 12000.0, 25000.0]
        rate_b = [r * 1.04 for r in rate_a]
        bd = bm.bjontegaard_bdrate(rate_a, psnr_a, rate_b, psnr_a)
        self.assertIsNotNone(bd)
        self.assertAlmostEqual(bd, 4.0, places=6)

        # Verify interpolated log-rate stays monotonic across every interior sub-interval.
        y_a = [math.log10(r) for r in rate_a]
        slopes = bm._pchip_slopes(psnr_a, y_a)
        for k in range(len(psnr_a) - 1):
            hk = psnr_a[k + 1] - psnr_a[k]
            delta = (y_a[k + 1] - y_a[k]) / hk
            c = (3.0 * delta - 2.0 * slopes[k] - slopes[k + 1]) / hk
            q = (slopes[k] + slopes[k + 1] - 2.0 * delta) / (hk * hk)
            for j in range(1, 20):
                s = hk * (j / 20.0)
                deriv = slopes[k] + 2.0 * c * s + 3.0 * q * s * s
                self.assertGreaterEqual(deriv, -1e-12)

        # Invalid/edge inputs.
        self.assertIsNone(bm.bjontegaard_bdrate(rate_a[:3], psnr_a, rate_b, psnr_a))
        self.assertIsNone(bm.bjontegaard_bdrate(rate_a, psnr_a, rate_b[:3], psnr_a[:3]))
        self.assertIsNone(bm.bjontegaard_bdrate(rate_a, [30.0, 31.0, 32.0, 33.0], rate_b, [34.0, 35.0, 36.0, 37.0]))
        self.assertIsNone(bm.bjontegaard_bdrate(rate_a + [30000.0], [32.2, 33.1, 33.4, 38.8, 38.8], rate_b, psnr_a))

    def test_fast_anchor_csv_and_precision_with_mock_encoders(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _, cfg, manifest = self._create_cli_fixture(root, "quick_9f", 1)
            (root / "clip.yuv").write_bytes(b"sample")
            args = ["benchmark_edabk.py", "--manifest", str(manifest), "--cfg", str(cfg),
                    "--modes", "fast", "--no-x265", "--no-verify-decode", "--config-suffix=-tile",
                    "--extra-args=--SliceMode=3"]
            off, on = root / "off.json", root / "on.json"
            csv_path, md = root / "points.csv", root / "report.md"
            for option in ("OFF", "ON"):
                folder = root / option
                (folder / "bin").mkdir(parents=True)
                (folder / "bin/EncApp").write_text(option)
                (folder / "CMakeCache.txt").write_text(f"EDABK_RMD_RECON_REF:BOOL={option}\n")

            def fake_encode(cmd, cwd):
                qp = cmd[cmd.index("-q") + 1]
                size = (100 if Path(cmd[0]).read_text() == "OFF" else 90) * (40 - qp)
                Path(cmd[cmd.index("-b") + 1]).write_bytes(bytes(size))
                rec = cmd[cmd.index("-o") + 1]
                if rec:
                    Path(rec).write_bytes(bytes(1280 * 720 * 3 // 2))
                return 0.1, 1.0, ""

            def run(option, out, *extra):
                argv = args + ["--encoder", str(root / option / "bin/EncApp"), "--json-out", str(out), *extra]
                values = [(v + 0.000123, v + 0.000456) for v in (42, 40, 38, 36)]
                with mock.patch.object(sys, "argv", argv), mock.patch("builtins.print"), \
                     mock.patch.object(bm, "run_timed", side_effect=fake_encode) as timed, \
                     mock.patch.object(bm, "compute_psnr", side_effect=values), \
                     mock.patch.object(bm, "compute_ssim", side_effect=[0.99123456, 0.98, 0.96, 0.94]):
                    self.assertEqual(bm.main(), 0)
                    self.assertEqual(timed.call_count, 5)  # Warm-up and four QPs, no anchor rerun.
                return json.loads(out.read_text())

            base = run("OFF", off)
            report = run("ON", on, "--fast-anchor-json", str(off), "--csv-out", str(csv_path), "--md-out", str(md))
            label = "edabk-fast-tile (1T)"
            clip = report["clips"]["FourPeople_720p60"]
            self.assertEqual(clip["reused_configs"], [clip["anchor_label"]])
            self.assertEqual(clip["configs"][clip["anchor_label"]], base["clips"]["FourPeople_720p60"]["configs"][label])
            self.assertEqual(clip["configs"][label][0]["y_psnr_db"], 42.000123)
            self.assertEqual(clip["configs"][label][0]["ssim"], 0.99123456)
            self.assertEqual(clip["bdrate_vs_edabk"][label],
                             dict(bd_rate_y_pct=-10.0, bd_rate_yuv_pct=-10.0, bd_rate_ssim_pct=-10.0))
            self.assertIn("-10.00%", md.read_text())
            with csv_path.open() as f:
                rows = list(csv.DictReader(f))
            self.assertEqual(len(rows), 8)
            self.assertEqual({(r["rmd_recon_ref"], r["reused"]) for r in rows}, {("OFF", "True"), ("ON", "False")})
            for r in rows:
                self.assertEqual(r["encoder_sha256"], hashlib.sha256(r["rmd_recon_ref"].encode()).hexdigest())

    def test_cli_rejects_two_anchors_before_loading_files(self):
        proc = subprocess.run(
            [sys.executable, str(TEST_DIR / "benchmark_edabk.py"), "--anchor-json", "exact.json",
             "--fast-anchor-json", "fast.json"], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("--anchor-json and --fast-anchor-json cannot be used together", proc.stderr)

    def test_fast_anchor_requires_matching_profile_and_distinct_binaries(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "anchor.json"
            entry = dict(name="clip", width=64, height=64, fps=30, frames=9, sha256="input")
            label = "edabk-fast (1T)"
            clip = dict(entry, configs={label: self._make_rd_runs(1.0)})
            doc = dict(dataset_set="quick_9f", cfg_sha256="cfg", extra_args=[], clips={"clip": clip},
                       encoder_build=dict(sha256="base"))
            params = dict(path=path, dataset="quick_9f", entries=[entry], cfg_hash="cfg", extra_args=[],
                          label=label, qps=[22, 27, 32, 37], build=dict(sha256="trial", rmd_recon_ref="ON"))
            for option in ("ON", "OFF", None):
                with self.subTest(rmd_recon_ref=option):
                    doc["encoder_build"]["rmd_recon_ref"] = option
                    path.write_text(json.dumps(doc))
                    bm.load_fast_anchor(**(params | dict(build=dict(sha256="trial", rmd_recon_ref=option))))
            for change in (dict(entries=[dict(entry, sha256="other")]), dict(cfg_hash="different"),
                           dict(label="edabk-fast-tile (1T)"), dict(qps=[0, 27, 32, 37]),
                           dict(extra_args=["--SliceMode=3"]), dict(build=doc["encoder_build"]), dict(build={})):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    bm.load_fast_anchor(**(params | change))
            doc["encoder_build"].pop("sha256")
            path.write_text(json.dumps(doc))
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                bm.load_fast_anchor(**params)

    def test_csv_accepts_legacy_build_without_cfg_or_rmd(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            encoder = root / "bin/EncApp"
            encoder.parent.mkdir()
            encoder.write_bytes(b"legacy")
            (root / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\n")
            report = {"dataset_set": "quick_9f", "encoder_build": bm.encoder_metadata(encoder),
                      "clips": {"clip": {"configs": {"edabk-fast (1T)": [{"qp": 22}]}}}}
            path = root / "points.csv"
            bm.write_points_csv(path, report)
            with path.open() as f:
                row = next(csv.DictReader(f))
            self.assertEqual(row["encoder_sha256"], hashlib.sha256(b"legacy").hexdigest())
            self.assertEqual(row["cfg_sha256"], "")
            self.assertEqual(row["rmd_recon_ref"], "")

    def test_workload_pools_ctus_and_tracks_peak_across_qps(self):
        runs = [
            {"qp": 32, "hw_stats": dict(ctus=1, tu_calls=100, tu_samples=700, max_tu_samples_per_ctu=700)},
            {"qp": 22, "hw_stats": dict(ctus=3, tu_calls=60, tu_samples=900, max_tu_samples_per_ctu=800)},
            {"qp": 37},
        ]
        summary = bm.workload_summary({"clip": {"configs": {"fast": runs}}})
        self.assertEqual(summary["fast"]["tu_calls_per_ctu"], 40)
        self.assertEqual(summary["fast"]["tu_samples_per_ctu"], 400)
        self.assertEqual(summary["fast"]["qps"], [22, 32])
        self.assertNotIn("late_satd_per_ctu", summary["fast"])
        self.assertIn("800 (clip, 22)", "\n".join(bm.workload_markdown(summary)))

    def test_fast_stats_compare_only_shared_points_and_export_all_rows(self):
        stats = dict(ctus=5, tu_calls=25, tu_count_by_size={"4x4": 20})
        configs = {
            "off": [{"qp": 22, "hw_stats": dict(stats, tu_calls=100)}, {"qp": 32, "hw_stats": stats}],
            "on": [{"qp": 22}, {"qp": 32, "hw_stats": dict(stats, tu_calls=15)}],
        }
        clips = {"clip": {"configs": configs, "reused_configs": ["off"]}}
        summary = bm.workload_summary(clips, ("off", "on"))
        self.assertEqual(summary["off"]["qps"], [32])
        self.assertEqual(summary["off"]["tu_calls_per_ctu"], 5)
        self.assertEqual(summary["on"]["tu_calls_per_ctu"], 3)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "points.csv"
            bm.write_points_csv(path, {"dataset_set": "quick_9f", "clips": clips})
            with path.open() as f:
                rows = list(csv.DictReader(f))
            self.assertEqual(len(rows), 4)
            self.assertEqual(rows[0]["tu_count_by_size_4x4"], "20")
            self.assertEqual(rows[2]["tu_calls"], "")
        configs["on"][1].pop("hw_stats")
        self.assertEqual(bm.workload_summary(clips, ("off", "on")), {})

    def test_stats_reconstruction_mismatch_fails_even_with_equal_bitstreams(self):
        with tempfile.TemporaryDirectory() as td:
            enc, cfg, manifest = self._create_cli_fixture(Path(td), "quick_9f", 1)
            argv = ["benchmark_edabk.py", "--manifest", str(manifest), "--cfg", str(cfg), "--encoder", str(enc),
                    "--stats-encoder", str(enc), "--modes", "fast", "--qps", "32", "--no-x265", "--no-verify-decode"]

            def fake_encode(cmd, cwd):
                Path(cmd[cmd.index("-b") + 1]).write_bytes(b"same")
                rec = cmd[cmd.index("-o") + 1]
                if rec:
                    Path(rec).write_bytes(bytes([int(cwd.name == "stats_run")]) * (1280 * 720 * 3 // 2))
                return 0.1, 1.0, ""

            with mock.patch.object(sys, "argv", argv), mock.patch.object(bm, "run_timed", side_effect=fake_encode):
                with self.assertRaisesRegex(RuntimeError, "reconstruction mismatch"):
                    bm.main()

    def test_benchmark_full90f_workflow_includes_s3_profile(self):
        wf_path = bm.EDABK_ROOT / ".github/workflows/benchmark-full90f.yml"
        wf_text = wf_path.read_text(encoding="utf-8")
        self.assertIn('"2x1-lf0-s3":', wf_text)
        self.assertIn("--SliceMode=3 --SliceArgument=1", wf_text)
        self.assertIn('"-t2x1-lf0-s3"', wf_text)


if __name__ == "__main__":
    unittest.main()
