"""Bounded, low-cost lot execution must not call development or reuse old controls."""
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from protocol import BRANCHES, checked, plan, batch_check
from relay import dispatch


class Routine(unittest.TestCase):
    def test_method_development_can_be_absent(self):
        for profile in BRANCHES:
            with self.subTest(profile=profile):
                c = checked({"profile":profile,"routine":True,"n":2})
                with patch("relay.plan",side_effect=AssertionError("should not redesign")):
                    check = dispatch({"command":"batch_check","config":c})
                    self.assertTrue(check["ok"])
                    prep = dispatch({"command":"prepare","config":c})
                    self.assertTrue(prep["ok"])
                    self.assertEqual([row["final"] for row in prep["rows"]],
                                     [row["final"] for row in check["rows"]])
                    r = dispatch({"command":"batch","config":c,"prep":prep,"index":0})
                    self.assertEqual(r["stage"],"batch")
                    self.assertTrue(r["qc"])
                    self.assertTrue(r["ok"])
                for command in ("design","forecast","pre","verify"):
                    with self.assertRaises(ValueError):
                        dispatch({"command":command,"config":c})

    def test_each_saving_has_a_counterfactual(self):
        for profile in BRANCHES:
            for spike in (True,False):
                c=checked({"profile":profile,"spike":spike,"n":6})
                old=plan(c)
                new=batch_check(c|{"routine":True})
                self.assertAlmostEqual(old["volume"]-new["volume"],new["avoidedSampleMl"],places=3)
                full={r["sku"]:r["qty"] for r in old["required"]}
                saved={r["sku"]:r["qty"] for r in new["avoided"]}
                for demand in new["required"]:
                    key=demand["sku"]
                    self.assertAlmostEqual(full[key]-demand["qty"],saved.get(key,0))

    def test_out_of_scope_is_blocked_before_preparation(self):
        for bad in ({"sampleMl":.5},{"fe":90},{"mg":0},{"ca":390},{"cu":.01}):
            c={"routine":True}|bad
            with self.assertRaises(ValueError):
                dispatch({"command":"prepare","config":c})

    def test_receipts_have_independent_sources(self):
        c=checked({"routine":True,"profile":"acid","n":3,"sampleMl":150})
        self.assertTrue(batch_check(c)["ok"])
        self.assertFalse(plan(c|{"routine":False})["ok"])
        with self.assertRaises(ValueError):
            dispatch({"command":"prepare","config":c|{"prepMode":"manual"}})
        prep=dispatch({"command":"prepare","config":c})
        with self.assertRaises(ValueError):
            dispatch({"command":"batch","config":c|{"titMode":"manual"},"prep":prep,"index":0})
