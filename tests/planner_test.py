import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from planner import PARAMETERS, compare, dominates
from protocol import BRANCHES, checked
from relay import dispatch


class Planning(unittest.TestCase):
    def test_pareto_and_boundaries(self):
        for profile in BRANCHES:
            c = checked({"profile": profile})
            ranking = compare(c, 3)
            self.assertNotIn(c["seed"], ranking["seeds"])
            self.assertGreaterEqual(ranking["preferred"], 0)
            records = ranking["records"]
            self.assertTrue(records[ranking["preferred"]]["front"])
            for row in records:
                self.assertLessEqual(set(row["patch"]), set(PARAMETERS))
                if row["front"]:
                    self.assertTrue(row["eligible"])
                    self.assertFalse(
                        any(dominates(other, row) for other in records if other["eligible"])
                    )

    def test_rescue_and_exclusions(self):
        ranking = compare(checked({"profile": "iron", "fe": 120, "wlFe": 600}), 3)
        self.assertFalse(ranking["records"][0]["eligible"])
        self.assertGreater(ranking["preferred"], 0)
        low = compare(checked({"profile": "panel", "sampleMl": 1}), 3)
        self.assertEqual(low["preferred"], -1)
        with self.assertRaises(ValueError):
            dispatch({"command": "compare", "config": {"routine": True}})

    def test_blind_to_test_fault(self):
        c = checked({"profile": "metals"})
        self.assertEqual(compare(c, 3), compare(c | {"fault": "unknown", "stageFault": "batch"}, 3))
