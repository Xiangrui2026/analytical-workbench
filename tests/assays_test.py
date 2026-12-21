"""Regression for a saved 0.6 proposal, composable assays and their manual path."""

from __future__ import annotations

import json
import sys
import unittest
from copy import deepcopy
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))

from assay_design import offline
from design_contract import parse_answer
from design_loop import turn
from measurement import run
from protocol import batch_check, checked
from simulation import prepare

TASK = "准确测定一瓶酱油中的氨基酸含量和总酸含量"


def start(mode="llm", pause=False, **c):
    return turn(
        dict(config=checked({"matrix": "酱油", "task": TASK} | c), mode=mode, autonomous=not pause)
    )


def send(response, **inputs):
    # JSON round trip to reproduce the standalone subprocess boundary.
    return turn(json.loads(json.dumps(dict(state=response["state"], **inputs))))


def stock(r):
    return send(
        r,
        inventory=[
            [dict(sku=q["sku"], ok=True) for q in row["required"]] for row in r["state"]["records"]
        ],
    )


def manual_curve(diluted_fraction, component):
    idx = component

    def signal(v):
        return v * (1 + idx * 0.02)

    return {
        f"x1_{idx}_low": dict(s0=0, s1=signal(0.10), s2=signal(0.25)),
        f"x1_{idx}_high": dict(s3=signal(0.5), s4=signal(0.75), s5=signal(1)),
        f"x1_{idx}_read": dict(
            sample=signal(diluted_fraction),
            reference=signal(0.45),
            spike=signal(diluted_fraction + 0.15),
        ),
        f"x1_{idx}_qc": dict(negative=0, end=0),
    }


def manual_run(fraction, net):
    values = {}
    for i in range(17):
        values.update(manual_curve(fraction, i))
    for role, amount in [("sample", net), ("reference", 8), ("spike", net + 2)]:
        values["x2_" + role] = dict(start=0.10, end=amount + 0.11, blank=0.01)
    return values


def manual_prep(trial):
    return {
        r["key"]: dict(transfer=r["transfer"], final=r["final"], standard=r["target"])
        for r in trial["design"]["rows"]
    }


class Assays(unittest.TestCase):
    def test_exact_brief_proposes_both_paths_and_preserves_audit(self):
        r = start()
        task = json.loads(r["messages"][1]["content"])
        self.assertEqual(task["permittedProfiles"], ["composed"])
        self.assertNotIn("panel", json.dumps(r["messages"]))
        self.assertEqual(task["task"], TASK)
        proposal = offline(r["state"])
        candidate = proposal["candidates"][1]
        candidate["parameters"]["dilution"] = "24.0"
        candidate["parameters"]["aliquot"] = 2
        proposal["workflow"]["pretreatment"] = "按新方案分样检测"
        ranked = stock(send(r, answer=proposal))
        self.assertEqual(ranked["state"]["stage"], "select")
        verdict = send(ranked, answer=dict(decision="select", index=1, reason="节省原液"))
        self.assertTrue(verdict["state"]["checks"]["ok"])
        self.assertEqual(len(verdict["state"]["checks"]["verify"]["values"]), 6)
        state = send(verdict, answer=dict(decision="submit", reason="核查通过", review="仅模拟"))[
            "state"
        ]
        self.assertEqual(state["stage"], "ready")
        trial = state["trial"]
        self.assertNotIn("approval", trial)
        self.assertEqual(trial["config"]["dilution"], 24)
        self.assertIn("按新方案分样检测", trial["design"]["sop"][2])
        self.assertIn("P33", trial["design"]["refs"])
        self.assertIn("S16", trial["design"]["refs"])
        self.assertEqual(len(trial["pre"]["runs"][0]["raw"]["x1"]["components"]), 17)
        self.assertAlmostEqual(trial["design"]["volume"], 2 * (2 + 10 / 24) * (3 + trial["config"]["n"]))
        self.assertGreater(len(trial["design"]["manualVariant"]["manual"]), 17)

    def test_manual_preparation_and_two_routes(self):
        r = stock(start(mode="local", pause=True))
        self.assertEqual(r["state"]["stage"], "pilot")
        r = send(r, pilotMode="manual")
        trial = r["state"]["trial"]
        c = trial["config"]
        prep = manual_prep(trial)
        r = send(r, readings=prep)
        raw = manual_run(40 / 5 / c["dilution"], 15 * c["aliquot"] / 9)
        partial = deepcopy(raw)
        del partial["x1_4_read"]
        with self.assertRaises(ValueError):
            send(r, readings=[partial, raw, raw])
        wrong = deepcopy(raw)
        wrong["x1_14_read"]["reference"] *= 1.3
        failed = send(r, readings=[wrong, raw, raw])["state"]
        self.assertFalse(failed["checks"]["ok"])
        r = send(r, readings=[raw] * 3)
        self.assertEqual(r["state"]["stage"], "manualVerify")
        samples = [manual_run(0.16, 3.5), manual_run(0.39, 7.1), manual_run(0.72, 12.8)]
        r = send(r, readings=samples)
        self.assertEqual(r["state"]["stage"], "ready")
        batch = c | dict(routine=True, n=2)
        recheck = batch_check(batch)
        self.assertTrue(recheck["ok"])
        self.assertEqual(recheck["volume"], 2 * trial["design"]["samplePath"]["perRunMl"])
        rows = manual_prep({"design": recheck})
        result = run(batch, "batch", 0, prepare(batch, "batch", rows), raw)
        self.assertEqual(result["origin"], "MIXED_UNVERIFIED")
        self.assertTrue(result["ok"])
        self.assertAlmostEqual(result["observations"][0]["value"], 40)
        self.assertAlmostEqual(result["observations"][1]["value"], 15)
        self.assertEqual(result["raw"]["x2"]["raw"][0]["trace"], [])
        self.assertFalse(batch_check(batch | dict(x2=1500))["ok"])

    def test_unlisted_target_and_no_search(self):
        brief = {"task": "研究茶饮中的咖啡因浓度"}
        auto = turn(dict(mode="llm", config=checked(brief), autonomous=True))
        self.assertNotIn("模拟水样", json.loads(auto["messages"][1]["content"])["matrix"])
        r = start(**brief, matrix="茶饮")
        answer = offline(start()["state"])
        answer["assays"] = [
            dict(
                name="咖啡因",
                method="分离后按峰面积拟合，先检查选择性",
                kind="curve",
                estimate=300,
                top=40,
                unit="mg/L",
            )
        ]
        answer["candidates"] = [
            dict(name="稀释一", parameters=dict(dilution=15)),
            dict(name="稀释二", parameters=dict(dilution=20)),
        ]
        r = stock(send(r, answer=answer))
        self.assertTrue(all(o["eligible"] for o in r["state"]["overview"]))
        trial = send(r, answer=dict(decision="select", index=0, reason="较强信号"))["state"]["trial"]
        self.assertEqual(trial["pre"]["runs"][0]["observations"][0]["name"], "咖啡因")
        self.assertNotIn("P33", trial["design"]["refs"])
        self.assertEqual(trial["design"]["method"], "M24")

    def test_unit_conversion_and_matrix_loss(self):
        r = start(scenario="ideal")
        proposal = offline(r["state"])
        proposal["assays"][1].update(unit="g/100mL", estimate=1.5)
        r = stock(send(r, answer=proposal))
        s = send(r, answer=dict(decision="select", index=0, reason="对比"))["state"]
        x = s["trial"]["pre"]["runs"][0]["raw"]["x2"]
        self.assertAlmostEqual(x["value"], 1.5)
        self.assertAlmostEqual(x["raw"][0]["net"], 15 * 2.5 / 9)
        r = start(fault="matrix")
        r = stock(send(r, answer=offline(r["state"])))
        fail = send(r, answer=dict(decision="select", index=0, reason="对比"))
        self.assertFalse(fail["state"]["checks"]["ok"])
        with self.assertRaises(ValueError):
            send(fail, answer=dict(decision="submit", reason="假通过", review="忽略核查"))

    def test_no_silent_substitution_or_overwriting(self):
        r = start()
        first = offline(r["state"])
        for k, v in [
            ("name", "氨基酸态氮"),
            ("name", "总氨基酸"),
            ("components", []),
            ("readings", [1, 2]),
            ("ok", True),
            ("unit", "g/kg"),
            ("estimate", 0),
        ]:
            p = deepcopy(first)
            p["assays"][0][k] = v
            with self.subTest(field=k, value=v), self.assertRaises(ValueError):
                send(r, answer=p)
        with self.assertRaises(ValueError):
            send(r, answer=first | dict(assays=first["assays"][:1]))
        for field in ("seed", "threshold", "tolerance", "x2", "script"):
            bad = deepcopy(first)
            bad["candidates"][0]["parameters"][field] = 1
            with self.assertRaises(ValueError):
                send(r, answer=bad)
        for task in ("测酱油中的总氨基酸和总酸", "测酱油中的氨基酸态氮和总酸", "测酱油中的总酸及铜"):
            self.assertEqual(start("local", task=task)["state"]["stage"], "hold")
        s = send(r, answer=dict(decision="concept", reason="缺少分离条件", plan="提出候选路径，先验证"))[
            "state"
        ]
        self.assertEqual(s["stage"], "hold")
        self.assertNotIn("trial", s)
        self.assertIn("concept", s)

    def test_new_request_does_not_inherit_measurements(self):
        old = stock(start(mode="local"))["state"]["trial"]["config"]
        r = turn(dict(mode="llm", config=old | dict(task="水样中的铜", matrix="水样"), autonomous=True))
        self.assertNotIn("assays", r["state"]["base"])
        self.assertNotIn("x1", r["state"]["base"])
        self.assertEqual(r["state"]["intent"]["profile"], "copper")

    def test_incomplete_sum_is_not_accepted(self):
        r = start()
        reply = offline(r["state"])
        reply["assays"][0]["components"] = reply["assays"][0]["components"][:-1]
        with self.assertRaisesRegex(ValueError, "数量"):
            send(r, answer=reply)
        other = start(task="研究替代基质中的铜", matrix="非标准母液")
        self.assertEqual(other["state"]["intent"]["profile"], "composed")

    def test_noise_and_duplicate_response(self):
        reply = '{"decision":"hold","reason":"需要复核"}'
        self.assertEqual(parse_answer(reply + " [P33]")["decision"], "hold")
        self.assertEqual(parse_answer(reply + "\n" + reply)["decision"], "hold")
        for bad in (
            reply + " [1,2]",
            reply + " {}",
            "[" + reply + "]",
            reply + reply.replace("hold", "submit"),
        ):
            with self.assertRaises(ValueError):
                parse_answer(bad)
