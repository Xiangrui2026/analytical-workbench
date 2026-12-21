"""Bounded, low-cost lot execution must not call development or reuse old controls."""

import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from protocol import BRANCHES, batch_check, checked, plan
from relay import dispatch


class Routine(unittest.TestCase):
    def test_engine_change_requires_new_batch(self):
        d = dispatch({"command": "design"})
        self.assertIn("试验顺序", d["sop"][d["sequenceIndex"]])
        stale = d["engine"] | {"digest": "previous"}
        with self.assertRaisesRegex(ValueError, "执行引擎"):
            dispatch({"command": "prepare", "engine": stale})
        check = dispatch(
            {"command": "batch_check", "config": {"routine": True, "n": 2}, "engine": stale}
        )
        self.assertEqual(check["engine"], d["engine"])
        self.assertIn("2 次", check["sequence"])

    def test_method_development_can_be_absent(self):
        for profile in BRANCHES:
            with self.subTest(profile=profile):
                c = checked({"profile": profile, "routine": True, "n": 2})
                with patch("relay.plan", side_effect=AssertionError("should not redesign")):
                    check = dispatch({"command": "batch_check", "config": c})
                    self.assertTrue(check["ok"])
                    prep = dispatch({"command": "prepare", "config": c})
                    self.assertTrue(prep["ok"])
                    self.assertEqual(
                        [row["final"] for row in prep["rows"]], [row["final"] for row in check["rows"]]
                    )
                    r = dispatch({"command": "batch", "config": c, "prep": prep, "index": 0})
                    self.assertEqual(r["stage"], "batch")
                    self.assertTrue(r["qc"])
                    self.assertTrue(r["ok"])
                for command in ("design", "forecast", "pre", "verify"):
                    with self.assertRaises(ValueError):
                        dispatch({"command": command, "config": c})

    def test_each_saving_has_a_counterfactual(self):
        for profile in BRANCHES:
            for spike in (True, False):
                c = checked({"profile": profile, "spike": spike, "n": 6})
                old = plan(c)
                new = batch_check(c | {"routine": True})
                self.assertAlmostEqual(old["volume"] - new["volume"], new["avoidedSampleMl"], places=3)
                full = {r["sku"]: r["qty"] for r in old["required"]}
                saved = {r["sku"]: r["qty"] for r in new["avoided"]}
                for demand in new["required"]:
                    key = demand["sku"]
                    self.assertAlmostEqual(full[key] - demand["qty"], saved.get(key, 0))

    def test_out_of_scope_is_blocked_before_preparation(self):
        for bad in ({"sampleMl": 0.5}, {"fe": 90}, {"mg": 0}, {"ca": 390}, {"cu": 0.01}):
            c = {"routine": True} | bad
            with self.assertRaises(ValueError):
                dispatch({"command": "prepare", "config": c})

    def test_receipts_have_independent_sources(self):
        c = checked({"routine": True, "profile": "acid", "n": 3, "sampleMl": 150})
        self.assertTrue(batch_check(c)["ok"])
        self.assertFalse(plan(c | {"routine": False})["ok"])
        with self.assertRaises(ValueError):
            dispatch({"command": "prepare", "config": c | {"prepMode": "manual"}})
        prep = dispatch({"command": "prepare", "config": c})
        with self.assertRaises(ValueError):
            dispatch({"command": "batch", "config": c | {"titMode": "manual"}, "prep": prep, "index": 0})
