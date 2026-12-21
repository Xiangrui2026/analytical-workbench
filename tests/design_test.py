"""Closed-loop decisions, matched trials and boundaries of the model interface."""

import json
import sys
import unittest
from copy import deepcopy
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from design_contract import FIELDS, candidate_list, parameters, parse_answer
from design_loop import turn
from method_evaluation import experiment
from protocol import DEFAULTS, PROFILES, checked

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


def autopilot(data):
    return turn(dict(state=deepcopy(data["state"]), pilotMode="auto"))


class Design(unittest.TestCase):
    def test_model_selects_titration_with_real_data(self):
        begin = start(operator="private-name", sample="private-id")
        self.assertNotIn("private-", json.dumps(begin["messages"]))
        compare = stock(answer(begin, PROPOSE))
        table = json.loads(compare["messages"][1]["content"])["candidates"]
        self.assertEqual([r["method"] for r in table], ["M02", "M23"])
        self.assertTrue(all(r["eligible"] for r in table))
        checked_result = answer(compare, dict(decision="select", index=1, reason="验证选择性"))
        self.assertEqual(checked_result["state"]["stage"], "pilot")
        self.assertNotIn("prep", checked_result["state"]["trial"])
        checked_result = autopilot(checked_result)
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

    def test_identical_explicit_profile_is_valid_for_every_method(self):
        for key in PROFILES:
            c = checked({"profile": key})
            param = parameters(key)[0]
            value = c[param]
            rows = candidate_list(
                c,
                [
                    dict(name="first", parameters={"profile": key, param: value}),
                    dict(name="second", profile=key.upper(), parameters={param: str(value * 1.1)}),
                ],
            )
            self.assertEqual(rows[0]["parameters"]["profile"], key)
            self.assertEqual(rows[1]["parameters"][param], value * 1.1)
        with self.assertRaisesRegex(ValueError, "未覆盖"):
            candidate_list(
                checked({}),
                [
                    dict(name="partial", parameters=dict(profile="metals")),
                    dict(name="full", parameters=dict(profile="panel")),
                ],
            )

    def test_panel_response_with_formatting_and_redundant_profile(self):
        begin = start(task=PROFILES["panel"]["task"])
        self.assertEqual(json.loads(begin["messages"][1]["content"])["permittedProfiles"], ["panel"])
        response = PROPOSE | dict(
            profile="M06",
            candidates=[
                dict(name="同一项目", parameters={"profile": "panel", "path": "10"}),
                dict(name="重复候选", parameters={"profile": "panel", "path": 10}),
                dict(name="独立分样", parameters={"profile": "panel", "path": 12}),
            ],
        )
        compare = stock(answer(begin, "结果如下\n" + json.dumps(response) + "\n"))
        self.assertEqual(len(compare["state"]["overview"]), 2)
        pending = answer(compare, dict(decision="select", index="0", reason="多组分核查"))
        self.assertNotIn("messages", pending)
        self.assertEqual(pending["state"]["stage"], "pilot")
        with self.assertRaisesRegex(ValueError, "模型响应"):
            answer(pending, dict(decision="submit", reason="未经实验"))
        judged = autopilot(pending)
        self.assertEqual(len(judged["state"]["trial"]["verify"]["runs"]), 3)
        self.assertTrue(judged["state"]["checks"]["ok"])

    def test_robust_identification_and_correction(self):
        for task, allowed in [
            ("水中Fe和Cu，Ca和Mg均需测定", ["panel"]),
            ("水中Cu浓度1.6 mg/L", ["copper", "copper_tit"]),
            ("水样中Fe(III)和Cu，单位 mg/L", ["metals"]),
        ]:
            permitted = json.loads(start(task=task)["messages"][1]["content"])["permittedProfiles"]
            self.assertCountEqual(permitted, allowed)
        with self.assertRaisesRegex(ValueError, "不能自动缩小"):
            answer(start(task="水中Cu和HCl同时测定"), PROPOSE)
        brief = start(task="研究Fe和Cu的定性定量")
        proposal = PROPOSE | dict(
            goal="FAST",
            candidates=[
                dict(name="A", parameters={"path": "10.0"}),
                dict(name="B", parameters={"path": 11}),
            ],
        )
        del proposal["profile"]
        compared = stock(answer(brief, proposal))
        self.assertEqual(compared["state"]["base"]["profile"], "metals")
        selected = answer(compared, dict(decision="SELECT", index="0", reason="核查", profile="M07"))
        self.assertEqual(selected["state"]["stage"], "pilot")
        with self.assertRaisesRegex(ValueError, "编号与当前步骤"):
            answer(compared, dict(decision="select", index=0, reason="冲突", profile="iron"))
        with self.assertRaisesRegex(ValueError, "修订必须更改"):
            answer(
                compared,
                dict(
                    decision="revise",
                    reason="仅改名",
                    candidates=[dict(name="等价", parameters={"path": 10})],
                ),
            )
        hand = turn(dict(state=deepcopy(selected["state"]), pilotMode="manual"))["state"]
        restored = turn(dict(state=hand, pilotMode="reselect"))["state"]
        self.assertEqual(restored["trial"], selected["state"]["trial"])

    def test_manual_optics_requires_original_readings(self):
        compare = stock(answer(start(), PROPOSE))
        pending = answer(compare, dict(decision="select", index=0, reason="人工光度"))
        hand = turn(dict(state=pending["state"], pilotMode="manual"))
        s = hand["state"]
        self.assertEqual(s["stage"], "manualPrep")
        d = s["trial"]["design"]
        prep = {
            r["key"]: dict(transfer=r["transfer"], final=r["final"], standard=r["target"])
            for r in d["rows"]
        }
        s = turn(dict(state=s, readings=prep))["state"]
        self.assertEqual(s["stage"], "manualPre")

        def reading(v):
            return dict(
                cu_low=dict(s0=0, s1=0.1, s2=0.25),
                cu_high=dict(s3=0.5, s4=0.75, s5=1),
                cu_read=dict(sample=v, reference=0.45, spike=v + 0.15),
                cu_qc=dict(negative=0, peak=560, end=0),
            )

        with self.assertRaisesRegex(ValueError, "光度质控"):
            turn(dict(state=deepcopy(s), readings=[{}] * 3))
        with self.assertRaisesRegex(ValueError, "缺少人工光度"):
            turn(dict(state=deepcopy(s), readings=[reading(0.24) | {"cu_qc": {}}] * 3))
        bad = turn(
            dict(
                state=deepcopy(s),
                readings=[reading(0.24) | {"cu_read": dict(sample=0.24, reference=0.22, spike=0.39)}]
                * 3,
            )
        )["state"]
        self.assertEqual(bad["stage"], "judge")
        self.assertFalse(bad["checks"]["ok"])
        self.assertNotIn("verify", bad["trial"])
        with self.assertRaisesRegex(ValueError, "机器检查失败"):
            answer({"state": bad}, dict(decision="submit", reason="忽略偏差", review="不允许"))
        s = turn(dict(state=s, readings=[reading(0.24)] * 3))["state"]
        self.assertEqual(s["stage"], "manualVerify")
        s = turn(dict(state=s, readings=[reading(v) for v in (0.16, 0.39, 0.72)]))["state"]
        self.assertEqual(s["stage"], "judge")
        s = answer({"state": s}, dict(decision="submit", reason="三水平符合预期", review="复核记录"))[
            "state"
        ]
        self.assertEqual(s["stage"], "ready")
        self.assertTrue(s["trial"]["pre"]["runs"][0]["raw"]["cu"]["origin"].startswith("MANUAL"))
        self.assertEqual(s["trial"]["pre"]["runs"][0]["raw"]["cu"]["scan"], [])
        self.assertAlmostEqual(
            s["trial"]["pre"]["summary"]["stats"][0]["mean"], 0.96 * s["trial"]["config"]["dilution"]
        )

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
        verdict = autopilot(verdict)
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
        last = autopilot(answer(rerun, dict(decision="select", index=0, reason="完成对照")))["state"]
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
