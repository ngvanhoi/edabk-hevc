import csv
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from fpga_check import BASELINE, budget, compare


class TestReplay(unittest.TestCase):
    ref = BASELINE / 'trace.csv'

    def test_identity(self):
        rows = list(compare(self.ref, self.ref))
        self.assertEqual(sum(r['trials'] for r in rows if r['mode'] == 'stall'), 4726)
        self.assertEqual([r['cycles_saved_pct'] for r in rows], [0]*5)
        self.assertEqual(rows[-1]['sdh_saved_pct'], 'n/a')
        self.assertEqual(len(list(budget(BASELINE))), 7)

    def test_reject_bad_trace(self):
        with self.ref.open() as f:
            data = list(csv.DictReader(f))
        for variant in [data[:-1], data + [data[0]]] + [
            [dict(data[0], **{name: value})] + data[1:] for name, value in
            [('trials', '1'), ('run', '0'), ('cycles', '-1'), ('sdh', '1'), ('bins', '999')]]:
            with self.subTest(rows=len(variant), first=variant[0]), TemporaryDirectory() as d:
                path = Path(d) / 'trace.csv'
                with path.open('w', newline='') as f:
                    writer = csv.DictWriter(f, fieldnames=data[0].keys())
                    writer.writeheader()
                    writer.writerows(variant)
                with self.assertRaises(ValueError):
                    list(compare(self.ref, path))


if __name__ == '__main__':
    unittest.main()
