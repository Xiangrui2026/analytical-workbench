"""Closed-loop decisions, matched trials and boundaries of the model interface."""

import json
import sys
import unittest
from copy import deepcopy
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from design_contract import FIELDS, parse_answer
from design_loop import turn
from method_evaluation import experiment
from protocol import DEFAULTS, checked

BRIEF = "已分离水样中的铜约 1.6 mg/L，比较光度法和滴定法，平行测定 3 次。"
PROPOSE = {
    "decision": "propose",
    "reason": "两种原理比较",
    "goal": "balanced",
    "profile": "copper",
    "strategy": {k: "方法假设" for k in FIELDS},
    "candidates": [
        {"name": "光度", "parameters": {"profile": "copper", "wlCu": 560}},
        {"name": "络合", "parameters": {"profile": "copper_tit", "aliquot": 25, "cuEdta": 0.125}},
    ],
}


def start(mode="llm", **kwargs):
    return turn(dict(config=DEFAULTS | {"task": BRIEF} | kwargs, mode=mode))


def stock(reply, available=True):
    state = reply["state"]
    inventory = [[dict(item, ok=available) for item in r["required"]] for r in state["records"]]
    return turn(dict(state=state, inventory=inventory))


def answer(reply, what):
    return turn(dict(state=deepcopy(reply["state"]), answer=what))


class Design(unittest.TestCase):
    def test_model_selects_titration_with_real_data(self):
        begin = start(operator="private-name", sample="private-id")
        self.assertNotIn("private-", json.dumps(begin["messages"]))
        compare = stock(answer(begin, PROPOSE))
        table = json.loads(compare["messages"][1]["content"])["candidates"]
        self.assertEqual([r["method"] for r in table], ["M02", "M23"])
        self.assertTrue(all(r["eligible"] for r in table))
        checked_result = answer(compare, dict(decision="select", index=1, reason="验证选择性"))
        trial = checked_result["state"]["trial"]
        self.assertEqual(trial["config"]["profile"], "copper_tit")
        self.assertEqual(trial["config"]["n"], 3)
        self.assertEqual(len(trial["verify"]["runs"]), 3)
        self.assertTrue(trial["pre"]["runs"][0]["raw"]["cu_tit"]["raw"][0]["trace"])
        output = answer(
            checked_result, dict(decision="submit", reason="偏差满足要求", review="确认已分离后再使用。")
        )["state"]
        self.assertNotIn("approval", output["trial"])
        self.assertEqual(output["trial"]["design"]["method"], "M23")
        self.assertIn("按 SOP 人工读数", "".join(output["trial"]["design"]["manualVariant"]["sop"]))
        self.assertNotIn("按 SOP 人工读数", "".join(output["trial"]["design"]["sop"]))

    def test_guardrails(self):
        begin = start()
        for key in (
            "seed",
            "minR2",
            "spike",
            "fault",
            "sampleMl",
            "script",
            "output",
            "operator",
            "n",
            "approval",
        ):
            a = deepcopy(PROPOSE)
            a["candidates"][0]["parameters"][key] = 1
            with self.assertRaises(ValueError):
                answer(begin, a)
        with self.assertRaises(ValueError):
            answer(begin, PROPOSE | {"profile": "iron"})
        with self.assertRaises(ValueError):
            answer(begin, PROPOSE | {"raw": {"fake": 1}})
        with self.assertRaises(ValueError):
            parse_answer('{"decision":"hold","decision":"approve","reason":"x"}')
        with self.assertRaises(ValueError):
            answer(begin, PROPOSE | {"strategy": {}})

    def test_inventory_rejection_and_human_hold(self):
        compare = stock(answer(start(), PROPOSE), False)
        with self.assertRaises(ValueError):
            answer(compare, dict(decision="select", index=0, reason="强制继续"))
        self.assertEqual(
            answer(compare, dict(decision="hold", reason="库存不够"))["state"]["stage"], "hold"
        )
        self.assertEqual(start("local", task="测铅")["state"]["stage"], "hold")

    def test_real_rejection_and_repair(self):
        selected = stock(answer(start(fault="matrix"), PROPOSE))
        verdict = answer(selected, dict(decision="select", index=0, reason="先光度测定"))
        self.assertFalse(verdict["state"]["checks"]["ok"])
        with self.assertRaises(ValueError):
            answer(verdict, dict(decision="submit", reason="看起来通过", review="越权"))
        self.assertNotIn('"fault"', verdict["messages"][1]["content"])
        fix = dict(
            decision="revise", reason="基质匹配", action="matrix", candidates=PROPOSE["candidates"][:1]
        )
        rerun = stock(answer(verdict, fix))
        with self.assertRaises(ValueError):
            answer(rerun, fix)
        last = answer(rerun, dict(decision="select", index=0, reason="完成对照"))["state"]
        self.assertTrue(last["checks"]["ok"])
        self.assertNotEqual(
            last["history"][0]["trial"]["config"]["seed"], last["trial"]["config"]["seed"]
        )
        self.assertFalse(last["history"][0]["checks"]["ok"])

    def test_paired_but_separate_screening(self):
        c = checked({"profile": "copper"})
        result = experiment(c, ["copper", "copper_tit", "log", "visual"], 4)
        a, b, screen, visual = result["rows"]
        self.assertTrue(a["eligible"] and b["eligible"])
        self.assertEqual([t["seed"] for t in a["trials"]], [t["seed"] for t in b["trials"]])
        self.assertEqual(a["stats"][0]["target"], b["stats"][0]["target"])
        self.assertNotIn("eligible", screen)
        self.assertIn("bandMatch", visual["stats"][0])
        self.assertNotIn("bias", visual["stats"][0])
        with self.assertRaises(ValueError):
            experiment(checked({"profile": "acid"}), ["copper_tit"], 3)
