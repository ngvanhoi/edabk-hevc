"""Numerical checks for quality.py. Run via unittest discovery from this directory."""
import math
import unittest

from quality import QUALITY, bd_rate


def curve(qs, multiplier=1.0):
    # A straight line in transformed quality vs log-rate space.
    return [{"kbps": multiplier * math.exp(q / 10), "psnr_y": q,
             "vmaf": 100 * (1 - 10 ** (-q / 10)), "float_ssim": 1 - 10 ** (-q / 10)}
            for q in qs]


class BdRateTest(unittest.TestCase):
    def setUp(self):
        self.anchor = curve([8, 10, 13, 17])

    def test_partial_overlap_with_known_rate_saving(self):
        test = curve([20, 18, 15, 12], 0.9)
        for metric in QUALITY:
            self.assertAlmostEqual(bd_rate(self.anchor, test, metric), -10.0)

    def test_missing_or_ambiguous_comparison(self):
        for qs in ([8, 10, 13], [18, 20, 22, 24], [8, 10, 10, 12]):
            self.assertIsNone(bd_rate(self.anchor, curve(qs), "vmaf"))
        for key, value in [("vmaf", 100), ("float_ssim", 1), ("psnr_y", math.nan),
                           ("kbps", 0), ("psnr_y", 20)]:
            candidate = curve([8, 10, 13, 17])
            candidate[1][key] = value
            self.assertIsNone(bd_rate(self.anchor, candidate, "vmaf" if key == "kbps" else key))
