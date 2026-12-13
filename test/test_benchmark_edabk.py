#!/usr/bin/env python3
"""Regression tests for benchmark_edabk parameter generation and anchor reuse rules."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TEST_DIR = Path(__file__).resolve().parent
EDABK_ROOT = TEST_DIR.parent
sys.path.insert(0, str(TEST_DIR))

import benchmark_edabk as bm  # noqa: E402


class BenchmarkUtilsTest(unittest.TestCase):
    def test_build_x265_params_has_info_zero_and_keeps_repeat_headers(self):
        p_st = bm.build_x265_params(32, single_thread=True)
        toks_st = p_st.split(":")
        self.assertIn("info=0", toks_st)
        self.assertIn("qp=32", toks_st)
        self.assertIn("keyint=1", toks_st)
        self.assertIn("pools=none", toks_st)
        self.assertIn("frame-threads=1", toks_st)
        self.assertIn("wpp=0", toks_st)
        self.assertNotIn("repeat-headers", p_st)

        p_mt = bm.build_x265_params(27, single_thread=False)
        toks_mt = p_mt.split(":")
        self.assertIn("info=0", toks_mt)
        self.assertIn("qp=27", toks_mt)
        self.assertNotIn("pools=none", toks_mt)
        self.assertNotIn("frame-threads=1", toks_mt)
        self.assertNotIn("wpp=0", toks_mt)
        self.assertNotIn("repeat-headers", p_mt)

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

        valid_clip = {
            "configs": {
                "x265-slow (1T)": [{"qp": qp, "x265_info": False, "bitrate_kbps": 900.0} for qp in qps]
            }
        }
        reused = bm.find_reusable_runs(valid_clip, "x265-slow (1T)", qps, expected_x265_info=False)
        self.assertIsNotNone(reused)
        self.assertTrue(all(r.get("x265_info") is False for r in reused))

    def test_gen1_anchor_allows_exact_and_rejects_legacy_x265(self):
        gen1_path = EDABK_ROOT / "docs/reports/data/gen1-full90f-results.json"
        if not gen1_path.is_file():
            self.skipTest("gen1-full90f-results.json not present")
        gen1 = json.loads(gen1_path.read_text(encoding="utf-8"))
        first_clip = next(iter(gen1["clips"].values()))
        self.assertIsNotNone(bm.find_reusable_runs(first_clip, "edabk-exact (1T)", [22, 27, 32, 37]))
        self.assertIsNone(
            bm.find_reusable_runs(first_clip, "x265-slow (1T)", [22, 27, 32, 37], expected_x265_info=False)
        )
        self.assertIsNone(
            bm.find_reusable_runs(first_clip, "x265-medium (MT)", [32], expected_x265_info=False)
        )

    def test_ci_style_merge_preserves_x265_info(self):
        prof0 = {
            "dataset_set": "full_90f",
            "git_commit": "abc1234",
            "compiler": "g++ 15.2.0",
            "modes": ["fast"],
            "qps": [22, 27, 32, 37],
            "x265_info": bm.X265_INFO_ENABLED,
            "clips": {
                "FourPeople_720p60": {
                    "width": 1280,
                    "height": 720,
                    "fps": 60,
                    "frames": 90,
                    "configs": {
                        "x265-slow (1T)": [
                            {"qp": qp, "x265_info": bm.X265_INFO_ENABLED, "bitrate_kbps": 10000.0}
                            for qp in (22, 27, 32, 37)
                        ]
                    },
                    "bdrate_vs_edabk": {},
                }
            },
        }
        per_clip = {
            "dataset_set": prof0["dataset_set"],
            "git_commit": prof0["git_commit"],
            "compiler": prof0["compiler"],
            "modes": prof0["modes"],
            "qps": prof0["qps"],
            "tile_configs": ["1x1"],
            "x265_info": prof0.get("x265_info"),
            "clips": {"FourPeople_720p60": prof0["clips"]["FourPeople_720p60"]},
        }
        agg = {
            "dataset_set": "full_90f",
            "commit_sha": "abc1234",
            "modes": per_clip["modes"],
            "tile_configs": per_clip.get("tile_configs", []),
            "qps": per_clip["qps"],
            "x265_info": per_clip.get("x265_info"),
            "clips": {"FourPeople_720p60": per_clip["clips"]["FourPeople_720p60"]},
        }
        self.assertIs(agg["x265_info"], False)
        reused = bm.find_reusable_runs(
            agg["clips"]["FourPeople_720p60"],
            "x265-slow (1T)",
            [22, 27, 32, 37],
            expected_x265_info=False,
        )
        self.assertIsNotNone(reused)
        self.assertEqual(len(reused), 4)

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

    def test_cli_exits_before_encode_when_anchor_lacks_exact_qp(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            dummy_enc = td_path / "EncApp"
            dummy_enc.write_text("#!/bin/sh\nexit 99\n", encoding="utf-8")
            dummy_cfg = td_path / "enc.cfg"
            dummy_cfg.write_text("# dummy\n", encoding="utf-8")
            dummy_manifest = td_path / "manifest.json"
            dummy_manifest.write_text(
                json.dumps(
                    {
                        "full_90f": [
                            {
                                "name": "FourPeople_720p60",
                                "file": str(td_path / "clip.yuv"),
                                "width": 1280,
                                "height": 720,
                                "fps": 60,
                                "frames": 90,
                            }
                        ]
                    }
                ),
                encoding="utf-8",
            )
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


if __name__ == "__main__":
    unittest.main()
