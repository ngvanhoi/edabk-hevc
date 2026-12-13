#!/usr/bin/env python3
"""Regression tests for benchmark_edabk parameter generation and anchor reuse rules."""

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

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
            doc_with_sha["clips"]["FourPeople_720p60"]["sha256"] = "deadbeef"
            sha_anchor_path = Path(td) / "sha_anchor.json"
            sha_anchor_path.write_text(json.dumps(doc_with_sha), encoding="utf-8")

            entry_match = [dict(self._make_sample_entry()[0], sha256="deadbeef")]
            self.assertIsNotNone(bm.load_anchor_json(sha_anchor_path, "full_90f", entry_match, [22, 27, 32, 37]))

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


if __name__ == "__main__":
    unittest.main()
