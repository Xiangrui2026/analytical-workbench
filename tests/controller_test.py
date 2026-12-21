"""Check estimator invariants, non-leakage and simulator export parity."""

import inspect
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from endpoint import local_balance
from instruments import prepare, titrate
from measurement import run
from protocol import checked


class Estimator(unittest.TestCase):
    def test_local_inverse(self):
        grid = [i / 10 for i in range(-7, 8)]
        for bias in (-0.4, 0, 0.45):
            points = [(3.9 + 0.01 * (10**p - 10**-p), 5 + p + bias) for p in grid]
            fit = local_balance(points, 3.91)
            self.assertTrue(fit["accepted"])
            self.assertAlmostEqual(fit["estimate"], 3.9)
            self.assertLess(fit["residualMl"], 1e-9)
        self.assertEqual(list(inspect.signature(local_balance).parameters), ["points", "crossing"])

    def test_ambiguous_endpoint_keeps_threshold(self):
        self.assertFalse(local_balance([], None)["accepted"])
        self.assertFalse(local_balance([(n, n / 100) for n in range(14)], 2.4)["accepted"])
        self.assertFalse(local_balance([(n, 5) for n in range(14)], 4.2)["accepted"])
        c = checked({"estimator": "crossing"})
        result = titrate(c, "batch", 1, "total", "sample", 2, 0.6, 10)
        self.assertEqual(result["estimator"], "crossing")
        self.assertEqual(result["final"], result["crossing"])

    def test_compact_mode_preserves_checks_and_results(self):
        for i, mechanism in enumerate(
            ("none", "interferent", "matrix", "unknown", "lag", "drift", "stock")
        ):
            c = checked({"fault": mechanism, "seed": 320 + i})
            prep = prepare(c, "pre")
            full = run(c, "batch", 0, prep)
            compact = run(c, "batch", 0, prep, retain=False)
            self.assertEqual(full["observations"], compact["observations"])
            self.assertEqual(full["qc"], compact["qc"])
            self.assertEqual(full["ok"], compact["ok"])
            self.assertTrue(any(q["kind"] == "peak" for q in compact["qc"]))
            self.assertFalse(compact["raw"]["fe"]["scan"])
