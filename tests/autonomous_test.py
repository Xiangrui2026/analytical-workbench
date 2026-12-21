"""Review-only flow, process blanks, independent evidence and replay boundaries."""

import json
import sys
import unittest
from copy import deepcopy
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from design_contract import FIELDS
from design_loop import turn
from measurement import run
from protocol import DEFAULTS, PROFILES, batch_check
from sample_path import DESCRIPTIONS
from simulation import prepare


def step(response, **inputs):
    return turn(dict(state=deepcopy(response["state"]), **inputs))


def stock(response):
    rows = response["state"]["records"]
    inv = [[item | dict(ok=True) for item in r["required"]] for r in rows]
    return step(response, inventory=inv)


class AutonomousDesign(unittest.TestCase):
    def test_all_briefs_reach_review_only(self):
        for profile in PROFILES.values():
            with self.subTest(profile=profile["id"]):
                r = turn(
                    dict(mode="local", autonomous=True, config=DEFAULTS | dict(task=profile["task"]))
                )
                s = stock(r)["state"]
                self.assertEqual(s["stage"], "ready")
                trial = s["trial"]
                self.assertNotIn("approval", trial)
                self.assertNotIn("runs", trial)
                self.assertEqual(s["pilotMode"], "auto")
                self.assertTrue(trial["study"]["automatic"])
                self.assertEqual(len(trial["pre"]["runs"]), 3)
                self.assertEqual(len(trial["verify"]["runs"]), 3)
                d = trial["design"]
                per = d["samplePath"]["perRunMl"]
                self.assertAlmostEqual(per * (trial["config"]["n"] + 3), d["volume"], places=3)
                reuse = batch_check(trial["config"] | dict(routine=True, n=2))
                self.assertAlmostEqual(reuse["volume"], per * 2, places=4)
                for variant in ["autoVariant", "manualVariant"]:
                    instructions = d[variant]["sop"]
                    self.assertIn("试样预处理", instructions[2])
                    self.assertTrue(instructions[d[variant]["sequenceIndex"]].startswith("试验顺序"))
                self.assertTrue(s["checks"]["pre"]["controls"]["processBlank"])
                first = s["records"][0]["trials"]
                self.assertFalse(set(t["seed"] for t in first) & set(trial["study"]["seeds"]))

    def test_ai_writes_preparation_and_drives_independent_study(self):
        r = turn(dict(mode="llm", autonomous=True, config=DEFAULTS))
        schema = json.loads(r["messages"][1]["content"])["schema"]
        self.assertIn("workflow", schema)
        answer = dict(
            decision="propose",
            profile="panel",
            goal="fast",
            strategy={k: k for k in FIELDS},
            workflow=DESCRIPTIONS | {"pretreatment": "分别保留铁铜形态。"},
            evaluationRepeats="5",
            candidates=[
                dict(name="第一候选", parameters=dict(path=10)),
                dict(
                    name="第二候选",
                    parameters=dict(aliquot=12.5, path=8),
                    pretreatment="第二候选分别混匀分样。",
                ),
            ],
            reason="比较分样和光程",
        )
        with self.assertRaisesRegex(ValueError, "预处理"):
            step(r, answer=answer | {"workflow": {}})
        compare = stock(step(r, answer=answer))
        judged = step(compare, answer=dict(decision="select", index=1, reason="减少用量"))
        s = judged["state"]
        self.assertEqual(s["stage"], "judge")
        self.assertNotIn("approval", s["trial"])
        self.assertEqual(s["trial"]["study"]["n"], 5)
        self.assertEqual(s["trial"]["study"]["rows"][0]["volume"], s["records"][0]["volume"])
        self.assertNotEqual(s["trial"]["study"]["rows"][0]["volume"], s["trial"]["design"]["volume"])
        self.assertIn("第二候选分别混匀分样", s["trial"]["design"]["sop"][2])
        self.assertGreater(len(s["checks"]["evaluation"]["methods"]), 2)
        self.assertTrue(s["checks"]["verify"]["controls"]["processBlank"])
        self.assertIn("samplePath", json.loads(judged["messages"][1]["content"]))
        with self.assertRaises(ValueError):
            step(judged, answer=dict(decision="submit", reason="好", review="通过", approval=True))
        final = step(judged, answer=dict(decision="submit", reason="验证通过", review="核对干扰"))
        self.assertEqual(final["state"]["stage"], "ready")

    def test_transfer_precedes_measurement(self):
        c = DEFAULTS | {"sampleModel": "cp-sample/1"}
        prep = prepare(c, "pre")
        raw = run(c, "pre", 0, prep)
        untreated = run(DEFAULTS, "pre", 0, prep)
        for key, r in raw["raw"].items():
            self.assertEqual(r["processing"]["spikeTiming"], "before")
            self.assertNotIn("processing", untreated["raw"][key])
        self.assertNotEqual(raw["observations"], untreated["observations"])
        self.assertEqual(raw, run(c, "pre", 0, prep))
        self.assertEqual(sum(it["kind"] == "processBlank" for it in raw["qc"]), 4)
        ideal = c | {"scenario": "ideal"}
        q = run(ideal, "pre", 0, prepare(ideal, "pre"))
        self.assertTrue(all(x["processing"]["retainedFraction"] == 1 for x in q["raw"].values()))

    def test_hold_cannot_start_a_batch(self):
        r = turn(dict(mode="llm", autonomous=True, config=DEFAULTS))
        s = step(r, answer=dict(decision="hold", reason="未知形态须复核"))["state"]
        self.assertEqual(s["stage"], "hold")
        self.assertNotIn("trial", s)
        self.assertNotIn("approval", s)
