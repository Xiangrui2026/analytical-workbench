"""Tests for ChemPilot 0.8: M26 colorimetry, solid prep, novice guidance, and LLM repair."""

from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))

import assays
from design_contract import parse_answer
from design_loop import turn
from lineage import EXECUTION_CONTRACT, SOURCES, fingerprint
from measurement import run
from protocol import batch_check, checked
from simulation import prepare


def run_local_autonomous(task, matrix="模拟水样，分样后各自处理", **extra):
    r = turn(dict(config=checked({"task": task, "matrix": matrix} | extra), mode="local", autonomous=True))
    if r["state"]["stage"] == "inventory":
        inv = [
            [dict(sku=q["sku"], ok=True) for q in row["required"]] for row in r["state"]["records"]
        ]
        r = turn(json.loads(json.dumps(dict(state=r["state"], inventory=inv))))
    return r["state"]


def send(r, **kwargs):
    return turn(json.loads(json.dumps(dict(state=r["state"], **kwargs))))


def stock_ok(r):
    inv = [
        [dict(sku=q["sku"], ok=True) for q in row["required"]] for row in r["state"]["records"]
    ]
    return send(r, inventory=inv)


class ColorimetryAndSolid(unittest.TestCase):
    def test_m26_water_iron_colorimetric_offline_end_to_end(self):
        state = run_local_autonomous("用手机比色测水里的铁")
        self.assertEqual(state["stage"], "ready")
        trial = state["trial"]
        self.assertNotIn("approval", trial)
        self.assertEqual(trial["design"]["method"], "M26")
        self.assertTrue(trial["design"]["hasColorimetric"])
        spec = trial["design"]["colorimetricSpec"]
        self.assertEqual(len(spec), 1)
        self.assertEqual(len(spec[0]["standards"]), 6)
        self.assertEqual(spec[0]["reagent"], "硫氰酸盐显色体系")

        raw_x1 = trial["pre"]["runs"][0]["raw"]["x1"]
        self.assertEqual(raw_x1["kind"], "colorimetric")
        self.assertEqual(len(raw_x1["rgbStandards"]), 6)
        self.assertIn("R", raw_x1["rgbSample"])
        self.assertIn(
            raw_x1["screeningVerdict"],
            ("明显低于阈值（初筛通过）", "临界区（建议精密复测）", "高于阈值（需精密确认）"),
        )
        self.assertTrue(state["beginnerSummary"])
        self.assertIn("批准", state["nextActionHint"])
        self.assertTrue(state["assumptions"])

    def test_m26_unlisted_analyte_llm_and_screening_verdicts(self):
        r = turn(
            dict(
                config=checked({"task": "用手机比色测饮用水中的余氯", "matrix": "饮用水", "scenario": "ideal"}),
                mode="llm",
                autonomous=True,
                evidence=[{"id": "M26", "title": "手机比色"}],
            )
        )
        self.assertIn("M26", [e["id"] for e in r["state"]["evidence"]])
        proposal = {
            "decision": "propose",
            "profile": "composed",
            "goal": "QUICK",
            "reason": "使用 DPD 手机比色快速测定余氯，所有浓度为模拟假设。",
            "beginnerSummary": "已设计 DPD 手机比色测余氯方案，拍照即可出结果。",
            "assays": [
                {
                    "name": "余氯（以 Cl₂ 计）",
                    "kind": "M26",
                    "unit": "mg/L",
                    "estimate": 0.5,
                    "top": 1.0,
                    "reagent": "DPD 显色体系",
                    "colorChannel": "G",
                    "threshold": 0.5,
                    "retestHalfWidth": 0.08,
                    "confirmatoryMethod": "UV-Vis 515 nm 精密光度法确认",
                    "method": "DPD 显色后同图手机比色，表观吸光度线性回归，临界及超标转精密确认。",
                }
            ],
            "strategy": {
                "qualitative": "空白与阴性对照排除假阳性",
                "screening": "同图 6 档标准色手机比色分档",
                "quantitative": "G 通道表观吸光度线性拟合",
                "interference": "核查氧化剂与浊度干扰",
                "confirmation": "临界与高侧转 UV-Vis 确认",
            },
            "workflow": {
                "sampling": "现场采样立即显色",
                "preservation": "避光密封，避免挥发",
                "pretreatment": "澄清过滤后直接显色",
                "quality": "空白、核查与加标质控",
                "reporting": "标明余氯形态与假设",
            },
            "candidates": [
                {"name": "直接显色", "parameters": {"dilution": "1.0"}},
                {"name": "两倍稀释", "parameters": {"dilution": 2}},
            ],
            "evaluationRepeats": 4,
        }
        # Wrap in <think> + code fence + trailing comma to verify LLM resilience simultaneously.
        quirky_reply = (
            "<think>先分析饮用水余氯浓度和 DPD 显色通道。</think>\n"
            "以下是方案：\n```json\n"
            + json.dumps(proposal, ensure_ascii=False).replace("}", ",}", 1)
            + "\n```\n请查收。"
        )
        ranked = stock_ok(send(r, answer=quirky_reply))
        self.assertEqual(ranked["state"]["stage"], "select")
        self.assertEqual(ranked["state"]["base"]["goal"], "fast")
        judged = send(ranked, answer={"decision": "select", "index": "0", "reason": "直接显色灵敏度高"})
        self.assertTrue(judged["state"]["checks"]["ok"])
        raw_x1 = judged["state"]["trial"]["pre"]["runs"][0]["raw"]["x1"]
        # At estimate=0.5, threshold=0.5 ± 0.08 -> borderline
        self.assertEqual(raw_x1["screeningVerdict"], "临界区（建议精密复测）")
        self.assertAlmostEqual(raw_x1["value"], 0.5, places=2)

        final = send(
            judged,
            answer={
                "decision": "submit",
                "reason": "三水平验证通过",
                "review": "模拟结果，实测需校准光照",
                "beginnerSummary": "饮用水余氯手机比色方案验证通过，可批准试跑。",
            },
        )["state"]
        self.assertEqual(final["stage"], "ready")
        self.assertIn("饮用水余氯", final["beginnerSummary"])

        # Verify fault injection still blocks submit
        r_fault = turn(
            dict(
                config=checked({"task": "用手机比色测饮用水中的余氯", "matrix": "饮用水", "fault": "matrix"}),
                mode="llm",
                autonomous=True,
            )
        )
        ranked_f = stock_ok(send(r_fault, answer=proposal))
        failed = send(ranked_f, answer={"decision": "select", "index": 0, "reason": "测试故障"})
        self.assertFalse(failed["state"]["checks"]["ok"])
        with self.assertRaises(ValueError):
            send(failed, answer={"decision": "submit", "reason": "强行通过", "review": "忽略"})

    def test_solid_tablet_vitc_offline_and_dimensional_accuracy(self):
        state = run_local_autonomous("测一片维C含量", scenario="ideal")
        self.assertEqual(state["stage"], "ready")
        trial = state["trial"]
        c = trial["config"]
        self.assertEqual(trial["design"]["volumeUnit"], "g")
        self.assertGreater(trial["design"]["totalMassG"], 0)
        self.assertEqual(c["assays"][0]["sampleState"], "solid")
        self.assertEqual(c["assays"][0]["unit"], "mg/tablet")
        # Exact recovery under ideal scenario
        val = trial["pre"]["runs"][0]["observations"][0]["value"]
        self.assertAlmostEqual(val, 100.0, places=3)

        # Routine batch reuse on solid tablet
        batch = c | dict(routine=True, n=2)
        recheck = batch_check(batch)
        self.assertTrue(recheck["ok"])
        self.assertEqual(recheck["volumeUnit"], "g")
        res = run(batch, "batch", 0, prepare(batch, "batch"))
        self.assertTrue(res["ok"])
        self.assertAlmostEqual(res["observations"][0]["value"], 100.0, places=3)

    def test_solid_colorimetric_vitc_and_soil_mg_per_kg(self):
        # 1. Solid colorimetric tablet offline
        state = run_local_autonomous("用手机比色测维生素C片")
        self.assertEqual(state["stage"], "ready")
        self.assertEqual(state["trial"]["design"]["method"], "M26")
        self.assertEqual(state["trial"]["design"]["volumeUnit"], "g")

        # 2. Exact solid mg/kg conversion math
        t = dict(name="土壤铁", kind="curve", sampleState="solid", unit="mg/kg", estimate=200.0, top=10.0)
        cfg = dict(assays.DEFAULT, sampleMassG=1.0, extractMl=50.0, dilution=2.0)
        # 200 mg/kg * 1 g = 0.2 mg in 50 mL = 4.0 mg/L; diluted 2x = 2.0 mg/L
        work = assays.working_concentration(cfg, t, 200.0)
        self.assertAlmostEqual(work, 2.0, places=9)
        self.assertAlmostEqual(assays.reported_from_working(cfg, t, work), 200.0, places=9)

        # 3. Solid LLM proposal with string numbers for sampleMassG & extractMl
        r = turn(
            dict(
                config=checked({"task": "测土壤中的铁含量", "matrix": "土壤", "scenario": "ideal"}),
                mode="llm",
                autonomous=True,
            )
        )
        prop = {
            "decision": "propose",
            "profile": "composed",
            "goal": "balanced",
            "reason": "土壤称样提取后外标测定",
            "assays": [
                {
                    "name": "土壤铁",
                    "kind": "curve",
                    "sampleState": "solid",
                    "unit": "mg/kg",
                    "estimate": 250,
                    "top": 10,
                    "method": "称样酸提定容过滤后外标测定，提取率需另行验证。",
                }
            ],
            "strategy": {
                "qualitative": "空白与对照",
                "screening": "比色初筛",
                "quantitative": "外标工作曲线",
                "interference": "核查基质效应",
                "confirmation": "三水平核查与加标",
            },
            "workflow": {"pretreatment": "研磨称样 1 g，提取定容 50 mL 过滤。"},
            "candidates": [
                {"name": "称样1g", "parameters": {"sampleMassG": "1.0", "extractMl": "50.0", "dilution": "1"}},
                {"name": "称样1.5g", "parameters": {"sampleMassG": 1.5, "extractMl": 50, "dilution": 1.5}},
            ],
            "evaluationRepeats": 4,
        }
        ranked = stock_ok(send(r, answer=prop))
        judged = send(ranked, answer={"decision": "select", "index": 0, "reason": "称样 1 g 占 50% FS"})
        self.assertTrue(judged["state"]["checks"]["ok"])
        self.assertAlmostEqual(judged["state"]["trial"]["pre"]["runs"][0]["observations"][0]["value"], 250.0, places=3)

        # 4. Solid units on liquid assay must still be rejected
        with self.assertRaises(ValueError):
            assays.normalize(
                [dict(name="液体项", kind="curve", unit="mg/kg", estimate=10, top=5, method="测试")],
                assays.hints("", "水样"),
            )

    def test_novice_vague_prompts_and_assumptions(self):
        # Vague water iron prompt
        state_fe = run_local_autonomous("测水里的铁")
        self.assertEqual(state_fe["stage"], "ready")
        self.assertTrue(state_fe["beginnerSummary"])
        self.assertTrue(state_fe["nextActionHint"])
        self.assertTrue(any("Fe(III)" in a for a in state_fe["assumptions"]))

        # Vague solid powder prompt
        state_solid = run_local_autonomous("测固体粉末样品中的目标物")
        self.assertEqual(state_solid["stage"], "ready")
        self.assertEqual(state_solid["trial"]["design"]["volumeUnit"], "g")
        self.assertTrue(state_solid["assumptions"])

        # Unsupported analyte still safely holds
        state_pb = run_local_autonomous("测铅")
        self.assertEqual(state_pb["stage"], "hold")
        self.assertIn("暂停", state_pb["beginnerSummary"])
        self.assertTrue(state_pb["nextActionHint"])

    def test_llm_malformed_recovery_and_strict_guardrails(self):
        # 1. <think> + prose + fenced JSON + trailing comma
        msg = '<think>thinking about {"fake": 1}</think>\n结果如下：\n```json\n{"decision": "hold", "reason": "缺少信息",}\n```\n说明完毕。'
        self.assertEqual(parse_answer(msg)["decision"], "hold")

        # 2. Strict guardrails still enforced
        for bad in (
            '{"decision":"hold","decision":"submit","reason":"dup"}',
            '{"decision":"hold","reason":"nan","x":NaN}',
            '{"decision":"hold","reason":"a"}{"decision":"submit","reason":"b"}',
            '[{"decision":"hold","reason":"arr"}]',
        ):
            with self.assertRaises(ValueError):
                parse_answer(bad)

    def test_lineage_contract_and_sources(self):
        fp = fingerprint()
        self.assertEqual(fp["contract"], EXECUTION_CONTRACT)
        self.assertEqual(fp["contract"], "cp-method/3")
        for mod in ("assays.py", "assay_plan.py", "assay_design.py", "assay_readings.py", "design_loop.py", "design_contract.py"):
            self.assertIn(mod, SOURCES)
            self.assertIn(mod, fp["files"])

    def test_real_user_glucose_messy_llm_all_three_stages(self):
        r = turn(
            dict(
                config=checked(
                    {"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}
                ),
                mode="llm",
                autonomous=True,
            )
        )
        # Simulate a typical real DeepSeek/OpenAI response: wrapped in {"proposal": ...},
        # extra metadata keys everywhere, single-object assays, omitted strategy/workflow subfields.
        messy_propose = {
            "proposal": {
                "title": "葡萄糖定量分析方案",
                "decision": "propose",
                "profile": "composed",
                "goal": "balanced",
                "rationale": "采用酶比色法或外标法定量测定葡萄糖，所有浓度为模拟假设。",
                "assumptions": ["假设原样葡萄糖约 10 g/L"],
                "notes": "请先过滤澄清",
                "confidence": 0.92,
                "assays": {
                    "analyte": "葡萄糖",
                    "type": "curve",
                    "units": "g/L",
                    "concentration": 10,
                    "calMax": 2.0,
                    "wavelength": 505,
                    "reagents": ["GOD-POD 酶试剂"],
                    "principle": "葡萄糖氧化酶-过氧化物酶偶联显色后外标法定量，需核查还原性干扰。",
                    "lod": 0.02,
                },
                "strategy": {
                    "quant": "外标工作曲线定量",
                    "interfere": "核查维生素C与色素干扰",
                    "extraNote": "harmless",
                },
                "workflow": {
                    "extraction": "离心过滤去除不溶物后稀释定容。",
                    "notes": "harmless workflow note",
                },
                "candidates": [
                    {
                        "name": "10倍稀释",
                        "description": "落在线性中段",
                        "parameters": {"dilution": "10"},
                    },
                    {
                        "name": "15倍稀释",
                        "notes": "留足加标余量",
                        "parameters": {"dilution": 15},
                    },
                ],
            }
        }
        ranked = stock_ok(send(r, answer=json.dumps(messy_propose, ensure_ascii=False)))
        self.assertEqual(ranked["state"]["stage"], "select")
        self.assertEqual(ranked["state"]["base"]["assays"][0]["name"], "葡萄糖")

        # Stage 2 (select) with extra keys & alias "selectedIndex"
        messy_select = {
            "decision": "select",
            "selectedIndex": "0",
            "candidateName": "10倍稀释",
            "confidence": 0.95,
            "explanation": "10倍稀释处于校准曲线 50% FS，偏差与重复性优良。",
        }
        judged = send(ranked, answer=json.dumps(messy_select, ensure_ascii=False))
        self.assertEqual(judged["state"]["stage"], "judge")
        self.assertTrue(judged["state"]["checks"]["ok"])

        # Stage 3 (submit) with extra keys & "risks" alias for "review"
        messy_submit = {
            "decision": "submit",
            "summary": "全部核查与三水平验证均通过。",
            "risks": "模拟数据仅供预演，实样需验证复杂基质中的还原性干扰。",
            "warnings": ["实测前核对酶试剂活性"],
            "confidence": 0.9,
        }
        final = send(judged, answer=json.dumps(messy_submit, ensure_ascii=False))["state"]
        self.assertEqual(final["stage"], "ready")
        self.assertNotIn("approval", final["trial"])

        # Security blocklist must STILL reject authority/fabrication keys everywhere
        for bad_key in ("approved", "inventory", "measured", "raw", "readings", "override"):
            bad = json.loads(json.dumps(messy_propose))
            bad["proposal"][bad_key] = True
            with self.subTest(bad_key=bad_key), self.assertRaises(ValueError):
                send(r, answer=json.dumps(bad, ensure_ascii=False))

    def test_glucose_dual_principle_offline_and_auto_complement_without_literature(self):
        # 1. Offline mode for glucose compares BOTH M24 UV-Vis and M25 Redox Titration head-to-head.
        r_off = turn(
            dict(
                config=checked({"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}),
                mode="local",
                autonomous=True,
                evidence=[],
            )
        )
        methods_off = {row["method"] for row in r_off["state"]["records"]}
        self.assertIn("M24", methods_off)
        self.assertIn("M25", methods_off)
        self.assertTrue(all(row["eligible"] for row in r_off["state"]["records"]))
        final_off = stock_ok(r_off)["state"]
        self.assertEqual(final_off["stage"], "ready")

        # 2. LLM returns ONLY UV-Vis (M24) with NO literature -> auto-complement adds M25 Titration,
        # and selecting the M25 Titration candidate completes the full verification loop cleanly.
        r_llm = turn(
            dict(
                config=checked({"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}),
                mode="llm",
                autonomous=True,
                evidence=[],
            )
        )
        uv_only_proposal = {
            "decision": "propose",
            "profile": "composed",
            "goal": "balanced",
            "reason": "仅给出 UV-Vis 外标候选（测试自动补全滴定对照）。",
            "assays": [
                {
                    "name": "葡萄糖",
                    "kind": "curve",
                    "photometryType": "enzymatic",
                    "wavelengthNm": 505,
                    "reagent": "GOD-POD 酶试剂",
                    "unit": "g/L",
                    "estimate": 10.0,
                    "top": 2.0,
                    "method": "GOD-POD 酶偶联显色 505 nm 外标定量。",
                }
            ],
            "strategy": {
                "qualitative": "空白与对照",
                "screening": "酶试纸或手机比色初筛",
                "quantitative": "505 nm 外标定量",
                "interference": "核查抗坏血酸干扰",
                "confirmation": "三水平核查与加标",
            },
            "workflow": {"pretreatment": "离心过滤澄清后稀释。"},
            "candidates": [
                {"name": "UV-Vis 10倍稀释", "parameters": {"dilution": 10}},
                {"name": "UV-Vis 15倍稀释", "parameters": {"dilution": 15}},
            ],
        }
        ranked = stock_ok(send(r_llm, answer=uv_only_proposal))
        overview = ranked["state"]["overview"]
        methods = [row["method"] for row in overview]
        self.assertIn("M24", methods)
        self.assertIn("M25", methods)
        tit_idx = methods.index("M25")
        self.assertTrue(overview[tit_idx]["eligible"])
        # Select the auto-complemented M25 Titration candidate!
        judged = send(ranked, answer={"decision": "select", "index": tit_idx, "reason": "选择氧化还原滴定法"})
        self.assertTrue(judged["state"]["checks"]["ok"])
        self.assertEqual(judged["state"]["trial"]["design"]["method"], "M25")
        done = send(judged, answer={"decision": "submit", "reason": "滴定验证通过", "review": "仅模拟"})["state"]
        self.assertEqual(done["stage"], "ready")

    def test_calcium_supplement_solid_routes_to_composed_and_tolerates_dilution_bleed(self):
        task = "补钙制剂中钙离子含量检测方法，需要极高精度，推荐滴定法。钙片中钙含量大约几十到几百毫克"
        r = turn(
            dict(
                config=checked({"task": task, "matrix": "补钙制剂固体."}),
                mode="llm",
                autonomous=True,
            )
        )
        # Must NOT be trapped in water-only hardness profile!
        self.assertEqual(r["state"]["intent"]["profile"], "composed")
        # LLM proposes complexometric EDTA titration AND accidentally emits `dilution` on the titration candidate.
        prop = {
            "decision": "propose",
            "profile": "composed",
            "goal": "precise",
            "reason": "补钙片固体称样酸溶后采用 EDTA 络合滴定测定钙离子。",
            "assays": [
                {
                    "name": "钙（以 Ca 计）",
                    "kind": "titration",
                    "titrationType": "complexometric",
                    "titrantName": "EDTA 二钠标准滴定液",
                    "endpoint": "pH 12 钙指示剂紫红变纯蓝",
                    "sampleState": "solid",
                    "unit": "mg/tablet",
                    "estimate": 200,
                    "factor": 40.078,
                    "method": "单片研磨酸溶定容后，在 pH 12 掩蔽镁条件下用 EDTA 络合滴定。",
                }
            ],
            "strategy": {
                "qualitative": "空白与钙标液对照",
                "screening": "显色初筛",
                "quantitative": "EDTA 络合滴定与光度法对比",
                "interference": "高 pH 掩蔽镁并加标验证",
                "confirmation": "三水平核查与平行精密度",
            },
            "workflow": {"pretreatment": "研细称取单片，稀盐酸溶解定容至 100 mL 过滤。"},
            "candidates": [
                {
                    "name": "EDTA 络合滴定 · 50 mmol/L",
                    "parameters": {
                        "sampleMassG": 1.0,
                        "extractMl": 100.0,
                        "aliquot": 10.0,
                        "titrant": 50.0,
                        "dilution": 10,  # Cross-method bleed: must be dropped gracefully, NOT fail!
                    },
                },
                {
                    "name": "EDTA 络合滴定 · 25 mmol/L",
                    "parameters": {
                        "sampleMassG": 1.0,
                        "extractMl": 100.0,
                        "aliquot": 5.0,
                        "titrant": 25.0,
                    },
                },
            ],
        }
        ranked = stock_ok(send(r, answer=prop))
        methods = [row["method"] for row in ranked["state"]["overview"]]
        # Both M25 (EDTA titration) and auto-complemented M24 (UV-Vis photometry) must be compared!
        self.assertIn("M25", methods)
        self.assertIn("M24", methods)
        self.assertTrue(all(row["eligible"] for row in ranked["state"]["overview"]))
        # Select EDTA titration (index 0) and complete loop
        judged = send(ranked, answer={"decision": "select", "index": 0, "reason": "EDTA 络合滴定精度高"})
        self.assertTrue(judged["state"]["checks"]["ok"])
        self.assertIn("EDTA", judged["state"]["trial"]["design"]["sop"][5] + " ".join(judged["state"]["trial"]["design"]["sop"]))
        final = send(judged, answer={"decision": "submit", "reason": "通过", "review": "实测核对镁干扰"})["state"]
        self.assertEqual(final["stage"], "ready")

    def test_all_titration_and_photometry_subclasses_normalize(self):
        for tt in ("acid_base", "redox", "complexometric", "precipitation"):
            res = assays.normalize(
                [
                    dict(
                        name=f"目标-{tt}",
                        kind="titration",
                        titrationType=tt,
                        titrantName="标准滴定液",
                        endpoint="电位终点",
                        unit="g/L",
                        estimate=5.0,
                        equivalent=58.44,
                        method="通用化学滴定测试",
                    )
                ],
                assays.hints("", "试样"),
            )
            self.assertEqual(res[0]["titrationType"], tt)
        for pt, kind in (("uv_vis", "curve"), ("chromogenic", "curve"), ("enzymatic", "curve"), ("smart_color", "colorimetric")):
            res = assays.normalize(
                [
                    dict(
                        name=f"目标-{pt}",
                        kind=kind,
                        photometryType=pt,
                        wavelengthNm=520,
                        reagent="显色剂",
                        unit="mg/L",
                        estimate=10.0,
                        top=2.0,
                        method="通用光度法测试",
                    )
                ],
                assays.hints("", "试样"),
            )
            self.assertEqual(res[0]["kind"], kind)

    def test_decoupled_execution_modes_pilot_and_routine(self):
        from relay import dispatch

        # 0. uvVisMode="manual" must be rejected everywhere.
        with self.assertRaisesRegex(ValueError, "instrument_sim"):
            checked({"profile": "iron", "uvVisMode": "manual"})

        # 1. Pilot: prepMode="manual" + titrationMode="auto" on acid titration (auto titrator uses manual prep).
        r = turn(dict(config=checked({"task": "测定水样中的一元强酸", "profile": "acid"}), mode="local", autonomous=False))
        r = stock_ok(r)
        self.assertEqual(r["state"]["stage"], "pilot")
        r = send(r, prepMode="manual", titrationMode="auto", uvVisMode="instrument_sim")
        self.assertEqual(r["state"]["stage"], "manualPrep")
        self.assertEqual(r["state"]["executionModes"]["prepMode"], "manual")
        self.assertEqual(r["state"]["executionModes"]["titrationMode"], "auto")
        self.assertEqual(r["state"]["executionModes"]["uvVisMode"], "instrument_sim")
        prep_inputs = {
            row["key"]: dict(transfer=row["transfer"], final=row["final"], standard=row["target"])
            for row in r["state"]["trial"]["design"]["rows"]
        }
        # Submitting manual prep automatically runs simulated titrator for pre & verify -> ready!
        done = send(r, readings=prep_inputs)["state"]
        self.assertEqual(done["stage"], "ready")
        self.assertEqual(done["trial"]["pre"]["runs"][0]["origin"], "MIXED_UNVERIFIED")
        self.assertEqual(done["trial"]["pre"]["runs"][0]["executionModes"]["prepMode"], "manual")
        self.assertEqual(done["trial"]["pre"]["runs"][0]["executionModes"]["titrationMode"], "auto")

        # 2. Pilot: prepMode="auto" + titrationMode="manual" on soy sauce (mixed curve + titration):
        #    Auto-prep runs immediately, curve (x1) runs UV-Vis simulator, ONLY titration (x2) asks for manual readings!
        r2 = turn(
            dict(
                config=checked({"task": "准确测定一瓶酱油中的氨基酸含量和总酸含量", "matrix": "酱油"}),
                mode="local",
                autonomous=False,
            )
        )
        r2 = stock_ok(r2)
        self.assertEqual(r2["state"]["stage"], "pilot")
        r2 = send(r2, prepMode="auto", titrationMode="manual", uvVisMode="instrument_sim")
        self.assertEqual(r2["state"]["stage"], "manualPre")
        self.assertIn("prep", r2["state"]["trial"])
        # Manual form must ONLY ask for titration keys (x2_*), NOT curve keys (x1_*)!
        manual_keys = [m["key"] for m in r2["state"]["trial"]["design"]["manual"]]
        self.assertTrue(manual_keys)
        self.assertTrue(all(k.startswith("x2_") for k in manual_keys))
        c2 = r2["state"]["trial"]["config"]

        def tit_only(net):
            return {
                "x2_sample": dict(start=0.10, end=net + 0.11, blank=0.01),
                "x2_reference": dict(start=0.10, end=8.11, blank=0.01),
                "x2_spike": dict(start=0.10, end=net + 2.11, blank=0.01),
            }

        pre_net = 15 * c2["aliquot"] / 9
        r2 = send(r2, readings=[tit_only(pre_net)] * 3)
        self.assertEqual(r2["state"]["stage"], "manualVerify")
        r2 = send(r2, readings=[tit_only(3.5), tit_only(7.1), tit_only(12.8)])
        self.assertEqual(r2["state"]["stage"], "ready")
        self.assertEqual(r2["state"]["trial"]["pre"]["runs"][0]["origin"], "MIXED_UNVERIFIED")

        # 3. Pilot: prepMode="manual" + uvVisMode="instrument_sim" on UV-Vis-only Fe(III):
        r3 = turn(dict(config=checked({"task": "测水样中的三价铁", "profile": "iron"}), mode="local", autonomous=False))
        r3 = stock_ok(r3)
        r3 = send(r3, prepMode="manual", titrationMode="auto", uvVisMode="instrument_sim")
        self.assertEqual(r3["state"]["stage"], "manualPrep")
        prep3 = {
            row["key"]: dict(transfer=row["transfer"], final=row["final"], standard=row["target"])
            for row in r3["state"]["trial"]["design"]["rows"]
        }
        done3 = send(r3, readings=prep3)["state"]
        self.assertEqual(done3["stage"], "ready")
        self.assertEqual(done3["trial"]["pre"]["runs"][0]["origin"], "MIXED_UNVERIFIED")
        self.assertEqual(done3["trial"]["pre"]["runs"][0]["executionModes"]["uvVisMode"], "instrument_sim")

        # 4. Routine/formal batch via relay.dispatch: manual prep + auto titration (no manual batch readings needed).
        batch_cfg = checked({"profile": "acid", "routine": True, "n": 2, "prepMode": "manual", "titrationMode": "auto", "uvVisMode": "instrument_sim"})
        chk = dispatch({"command": "batch_check", "config": batch_cfg})
        man_prep = {
            row["key"]: dict(transfer=row["transfer"], final=row["final"], standard=row["target"])
            for row in chk["rows"]
        }
        prep_res = dispatch({"command": "prepare", "config": batch_cfg, "manual": man_prep})
        self.assertTrue(prep_res["ok"])
        run_res = dispatch({"command": "batch", "config": batch_cfg, "prep": prep_res, "index": 0})
        self.assertTrue(run_res["ok"])
        self.assertEqual(run_res["origin"], "MIXED_UNVERIFIED")
        self.assertEqual(run_res["executionModes"]["prepMode"], "manual")
        self.assertEqual(run_res["executionModes"]["titrationMode"], "auto")
        self.assertEqual(run_res["executionModes"]["uvVisMode"], "instrument_sim")

    def test_bulletproof_assays_recovery_all_four_llm_shapes(self):
        task = "固体补钙制剂中钙离子含量检测方法，推荐高精度滴定法，钙含量约 200 mg/片"
        base_cfg = checked({"task": task, "matrix": "固体补钙制剂"})
        common_cands = [
            {
                "name": "EDTA 络合滴定",
                "parameters": {"sampleMassG": 1.0, "extractMl": 100.0, "aliquot": 10.0, "titrant": 50.0},
            },
            {
                "name": "EDTA 络合滴定（低浓度）",
                "parameters": {"sampleMassG": 1.0, "extractMl": 100.0, "aliquot": 5.0, "titrant": 25.0},
            },
        ]
        ca_assay = {
            "name": "钙（以 Ca 计）",
            "kind": "titration",
            "titrationType": "complexometric",
            "titrantName": "EDTA 二钠标准滴定液",
            "endpoint": "pH 12 钙指示剂终点",
            "sampleState": "solid",
            "unit": "mg/tablet",
            "estimate": 200,
            "equivalent": 40.078,
            "method": "称样酸溶后 EDTA 络合滴定。",
        }
        # Shape 1: synonym key ("analytes")
        r1 = turn(dict(config=base_cfg, mode="llm", autonomous=True))
        s1 = stock_ok(
            send(
                r1,
                answer={
                    "decision": "propose",
                    "reason": "使用 analytes 同义键",
                    "analytes": [ca_assay],
                    "candidates": common_cands,
                },
            )
        )
        self.assertEqual(s1["state"]["stage"], "select")
        self.assertEqual(s1["state"]["base"]["assays"][0]["name"], "钙（以 Ca 计）")

        # Shape 2: assays as dict map {"钙": {...}} without inner name
        ca_no_name = {k: v for k, v in ca_assay.items() if k != "name"}
        r2 = turn(dict(config=base_cfg, mode="llm", autonomous=True))
        s2 = stock_ok(
            send(
                r2,
                answer={
                    "decision": "propose",
                    "reason": "使用字典映射 assays",
                    "assays": {"钙（以 Ca 计）": ca_no_name},
                    "candidates": common_cands,
                },
            )
        )
        self.assertEqual(s2["state"]["stage"], "select")
        self.assertEqual(s2["state"]["base"]["assays"][0]["name"], "钙（以 Ca 计）")

        # Shape 3: nested inside design.targets
        r3 = turn(dict(config=base_cfg, mode="llm", autonomous=True))
        s3 = stock_ok(
            send(
                r3,
                answer={
                    "decision": "propose",
                    "reason": "嵌套在 design.targets 中",
                    "design": {"targets": [ca_assay]},
                    "candidates": common_cands,
                },
            )
        )
        self.assertEqual(s3["state"]["stage"], "select")

        # Shape 4: top-level assays completely omitted, only candidates provided
        r4 = turn(dict(config=base_cfg, mode="llm", autonomous=True))
        s4 = stock_ok(
            send(
                r4,
                answer={
                    "decision": "propose",
                    "reason": "仅提供 candidates，省略了 assays",
                    "candidates": common_cands,
                },
            )
        )
        self.assertEqual(s4["state"]["stage"], "select")
        self.assertEqual(s4["state"]["base"]["assays"][0]["unit"], "mg/tablet")
        self.assertTrue(any("自动推导" in n for n in s4["state"].get("notices", [])))

    def test_titrant_standardization_auto_and_manual_all_types(self):
        from protocol import plan
        from relay import dispatch

        # 1. NaOH / KHP via water acid profile: design spec + auto standardization + manual calculation
        c_acid = checked({"profile": "acid", "titrant": 100.0})
        d_acid = plan(c_acid)
        self.assertEqual(len(d_acid["standardizationSpecs"]), 1)
        spec_naoh = d_acid["standardizationSpecs"][0]
        self.assertIn("KHP", spec_naoh["primaryStandard"])
        self.assertAlmostEqual(spec_naoh["molarMass"], 204.22, places=2)
        self.assertEqual(len(spec_naoh["sopSteps"]), 4)
        self.assertTrue(all(s.get("fillGuide") for s in spec_naoh["sopSteps"]))

        # Auto standardization via relay command
        auto_res = dispatch({"command": "standardize_titrant", "config": c_acid, "sku": "naoh", "mode": "auto"})
        self.assertTrue(auto_res["ok"])
        self.assertEqual(auto_res["origin"], "SIMULATED")
        self.assertEqual(auto_res["nominalMmolL"], 100.0)
        self.assertEqual(auto_res["errors"], [])
        self.assertEqual(len(auto_res["replicates"]), 3)
        self.assertAlmostEqual(auto_res["meanMmolL"], 100.0, delta=0.5)

        # Auto prepare attaches standardizations automatically
        prep_auto = prepare(c_acid, "pre")
        self.assertTrue(prep_auto["ok"])
        self.assertEqual(len(prep_auto["standardizations"]), 1)
        self.assertEqual(prep_auto["standardizations"][0]["origin"], "SIMULATED")

        # Manual standardization with exact KHP replicates (408.44 mg / 20.00 mL -> 100.00 mmol/L)
        man_res = dispatch(
            {
                "command": "standardize_titrant",
                "config": c_acid,
                "sku": "naoh",
                "mode": "manual",
                "replicates": [
                    {"massMg": 408.44, "volumeMl": 20.00},
                    {"massMg": 408.85, "volumeMl": 20.02},
                    {"massMg": 408.03, "volumeMl": 19.98},
                ],
            }
        )
        self.assertTrue(man_res["ok"])
        self.assertEqual(man_res["origin"], "MANUAL_UNVERIFIED")
        self.assertAlmostEqual(man_res["meanMmolL"], 100.0, places=2)
        self.assertLess(man_res["rsdPct"], 0.1)

        # Missing manual replicate must fail strictly (never fabricate)
        with self.assertRaises(ValueError):
            dispatch(
                {
                    "command": "standardize_titrant",
                    "config": c_acid,
                    "sku": "naoh",
                    "mode": "manual",
                    "replicates": [{"massMg": 408.44, "volumeMl": 20.00}],
                }
            )

        # 2. EDTA / CaCO3 via hardness profile
        c_edta = checked({"profile": "hardness", "edta": 10.0})
        d_edta = plan(c_edta)
        self.assertIn("CaCO₃", d_edta["standardizationSpecs"][0]["primaryStandard"])
        edta_man = dispatch(
            {
                "command": "standardize_titrant",
                "config": c_edta,
                "sku": "edta",
                "mode": "manual",
                "replicates": [
                    {"massMg": 20.018, "volumeMl": 20.00},
                    {"massMg": 20.038, "volumeMl": 20.02},
                    {"massMg": 19.998, "volumeMl": 19.98},
                ],
            }
        )
        self.assertTrue(edta_man["ok"])
        self.assertAlmostEqual(edta_man["meanMmolL"], 10.0, places=2)

        # 3. Redox I2 / K2Cr2O7 via composed glucose titration + custom AI primary standard
        c_redox = checked(
            assays.configure(
                checked({"task": "葡萄糖氧化还原滴定", "matrix": "试样"}),
                [
                    dict(
                        name="葡萄糖",
                        kind="titration",
                        titrationType="redox",
                        titrantName="碘/硫代硫酸钠标准滴定液",
                        endpoint="淀粉蓝褪色终点",
                        unit="g/L",
                        estimate=10.0,
                        equivalent=90.08,
                        method="碘量法氧化还原滴定",
                    )
                ],
                assays.hints("葡萄糖氧化还原滴定", "试样"),
            )
            | {"aliquot": 5.0, "titrant": 100.0}
        )
        d_redox = plan(c_redox)
        self.assertIn("K₂Cr₂O₇", d_redox["standardizationSpecs"][0]["primaryStandard"])
        self.assertEqual(d_redox["standardizationSpecs"][0]["ratio"], 6.0)
        self.assertTrue(
            any("滴定液标定" in s["title"] and s.get("fillGuide") for s in d_redox["beginnerSopGuide"])
        )
        # K2Cr2O7: 98.06 mg * 6 * 1000 / (294.18 * 20.00) = 100.00 mmol/L
        redox_man = dispatch(
            {
                "command": "standardize_titrant",
                "config": c_redox,
                "sku": "naoh",
                "mode": "manual",
                "replicates": [
                    {"massMg": 98.06, "volumeMl": 20.00},
                    {"massMg": 98.16, "volumeMl": 20.02},
                    {"massMg": 97.96, "volumeMl": 19.98},
                ],
            }
        )
        self.assertTrue(redox_man["ok"])
        self.assertAlmostEqual(redox_man["meanMmolL"], 100.0, places=2)

        # 4. Custom AI primary standard fields on titration assay
        c_custom = checked(
            assays.configure(
                checked({"task": "自定义滴定标定", "matrix": "试样"}),
                [
                    dict(
                        name="氯离子",
                        kind="titration",
                        titrationType="precipitation",
                        titrantName="AgNO3 标准液",
                        endpoint="砖红色终点",
                        primaryStandard="高纯基准氯化钾 (KCl)",
                        standardMolarMass=74.55,
                        standardRatio=1.0,
                        standardIndicator="铬酸钾",
                        standardEndpoint="出现砖红色沉淀",
                        unit="g/L",
                        estimate=5.0,
                        equivalent=35.45,
                        method="沉淀滴定",
                    )
                ],
                assays.hints("自定义滴定标定", "试样"),
            )
            | {"aliquot": 5.0, "titrant": 100.0}
        )
        d_custom = plan(c_custom)
        self.assertEqual(d_custom["standardizationSpecs"][0]["primaryStandard"], "高纯基准氯化钾 (KCl)")
        self.assertAlmostEqual(d_custom["standardizationSpecs"][0]["molarMass"], 74.55, places=2)

    def test_user_candidate_switching_and_m26_mandatory_photo_gate(self):
        # 1. User switches between UV-Vis (M24) and Titration (M25) directly without re-calling LLM or running all
        r = turn(
            dict(
                config=checked({"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}),
                mode="local",
                autonomous=False,
            )
        )
        r = stock_ok(r)
        s = r["state"]
        self.assertEqual(s["stage"], "pilot")
        self.assertEqual(s["selection"]["by"], "ai")
        ai_idx = s["aiPreferredIndex"]
        # Pick an eligible candidate with a DIFFERENT method than AI's pick
        alt_idx = next(
            i
            for i, row in enumerate(s["overview"])
            if row["eligible"] and row["method"] != s["overview"][ai_idx]["method"]
        )
        switched = send(r, selectCandidate=alt_idx)["state"]
        self.assertEqual(switched["stage"], "pilot")
        self.assertEqual(switched["selection"]["index"], alt_idx)
        self.assertEqual(switched["selection"]["by"], "user")
        self.assertEqual(switched["aiPreferredIndex"], ai_idx)
        self.assertEqual(switched["trial"]["design"]["method"], s["overview"][alt_idx]["method"])
        self.assertNotIn("pre", switched["trial"])

        # 2. Interactive M26 colorimetric pilot MUST require photoResult (never auto-simulate real photo)
        r_m26 = turn(
            dict(
                config=checked({"task": "用手机比色测水里的铁"}),
                mode="local",
                autonomous=False,
            )
        )
        r_m26 = stock_ok(r_m26)
        self.assertEqual(r_m26["state"]["stage"], "pilot")
        self.assertTrue(r_m26["state"]["executionModes"]["hasColorimetric"])
        self.assertTrue(r_m26["state"]["executionModes"]["colorimetricRequiresPhoto"])
        # Attempting auto pilot without photoResult must be rejected!
        with self.assertRaisesRegex(ValueError, "必须上传并分析比色照片"):
            send(r_m26, pilotMode="auto")
        # Submitting photoResult from Smart Color succeeds and records PHOTO_IMPORTED!
        done_m26 = send(
            r_m26,
            photoResult={
                "model": "LogB",
                "summary": "实拍照片分析完成：X1 明显低于阈值（初筛通过）",
                "samples": [{"label": "X1", "estimate": 8.4, "verdict": "明显低于阈值（初筛通过）"}],
            },
        )["state"]
        self.assertEqual(done_m26["stage"], "ready")
        self.assertEqual(done_m26["trial"]["photoResult"]["origin"], "PHOTO_IMPORTED")
        self.assertTrue(done_m26["checks"]["photo"]["ok"])

    def test_pilot_all_partial_gating_and_routine_recommendation(self):
        from relay import dispatch

        # 1. Partial pilot (single candidate) marks ONLY tested candidate verified; all others remain untested (not reusable)
        r_part = turn(
            dict(
                config=checked({"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}),
                mode="local",
                autonomous=False,
            )
        )
        r_part = stock_ok(r_part)
        self.assertTrue(all(m["status"] == "untested" and not m["reusable"] for m in r_part["state"]["verifiedMethods"]))
        sel_idx = r_part["state"]["selection"]["index"]
        r_one = send(r_part, pilotMode="auto")["state"]
        self.assertEqual(r_one["stage"], "ready")
        vm_one = r_one["verifiedMethods"]
        self.assertEqual(sum(1 for m in vm_one if m["reusable"]), 1)
        self.assertEqual(vm_one[sel_idx]["status"], "verified")
        self.assertTrue(all(m["status"] == "untested" and not m["reusable"] for i, m in enumerate(vm_one) if i != sel_idx))

        # recommend_routine must NEVER recommend untested candidates
        rec_one = dispatch({"command": "recommend_routine", "methods": vm_one, "goal": "fast", "sampleMl": 500})
        self.assertTrue(rec_one["ok"])
        self.assertEqual(rec_one["recommendedIndex"], sel_idx)

        # 2. pilotAll=True runs pilot+verify on ALL eligible non-photo candidates so both M24 & M25 become reusable!
        r_all = turn(
            dict(
                config=checked({"task": "葡萄糖含量检测方法，检测葡萄糖", "matrix": "含葡萄糖的复杂试样。"}),
                mode="local",
                autonomous=False,
            )
        )
        r_all = stock_ok(r_all)
        done_all = send(r_all, pilotAll=True)["state"]
        self.assertEqual(done_all["stage"], "ready")
        vm_all = done_all["verifiedMethods"]
        self.assertEqual(len(vm_all), len(done_all["candidates"]))
        self.assertTrue(all(m["status"] == "verified" and m["reusable"] for m in vm_all))
        self.assertEqual(done_all["trial"]["design"]["verifiedMethods"], vm_all)
        methods_verified = {m["method"] for m in vm_all}
        self.assertIn("M24", methods_verified)
        self.assertIn("M25", methods_verified)

        # 3. Condition-aware recommend_routine across fast / precise / tight sampleMl
        rec_fast = dispatch({"command": "recommend_routine", "methods": vm_all, "goal": "fast", "sampleMl": 500})
        rec_prec = dispatch({"command": "recommend_routine", "methods": vm_all, "goal": "precise", "sampleMl": 500})
        self.assertTrue(rec_fast["ok"] and rec_prec["ok"])
        self.assertTrue(rec_fast["reasonZh"] and rec_prec["reasonZh"])
        # Tight sampleMl (smaller than all volumes) -> ok=False with clear message
        rec_tiny = dispatch({"command": "recommend_routine", "methods": vm_all, "goal": "balanced", "sampleMl": 0.1})
        self.assertFalse(rec_tiny["ok"])
        self.assertEqual(rec_tiny["recommendedIndex"], -1)
        self.assertTrue(rec_tiny["needsNewVersion"])

        # 4. sampleNote subtle difference analysis: turbidity/deep color favors M25 titration; matrix change flags needsNewVersion
        rec_turbid = dispatch(
            {
                "command": "recommend_routine",
                "methods": vm_all,
                "goal": "balanced",
                "sampleMl": 500,
                "sampleNote": "这批样品颜色深且略有浑浊沉淀",
            }
        )
        self.assertTrue(rec_turbid["ok"])
        self.assertEqual(rec_turbid["method"], "M25")
        self.assertTrue(rec_turbid["differenceWarnings"])
        self.assertFalse(rec_turbid["needsNewVersion"])

        rec_shift = dispatch(
            {
                "command": "recommend_routine",
                "methods": vm_all,
                "goal": "balanced",
                "sampleMl": 500,
                "sampleNote": "本次更换基质且浓度超出范围",
            }
        )
        self.assertTrue(rec_shift["needsNewVersion"])
        self.assertTrue(any("派生新设计" in w for w in rec_shift["differenceWarnings"]))

    def test_ionic_activity_models_and_ablation(self):
        import activity
        from precision_sim import estimate_precision
        from relay import dispatch
        from titration import acid_ph, sensor

        # 1. Water properties & Kw(T) monotonicity across 0-60 C
        _, _, _, a25, b25 = activity.water_properties(25.0)
        self.assertAlmostEqual(a25, 0.5092, delta=0.003)
        self.assertAlmostEqual(b25, 3.287, delta=0.02)
        self.assertGreater(activity.kw_thermo(60.0), activity.kw_thermo(25.0))
        self.assertGreater(activity.kw_thermo(25.0), activity.kw_thermo(0.0))

        # 2. Activity coefficients & effective K shift under Davies & SIT
        g_ca_davies = activity.gamma(2, 0.2, "davies", 25.0, species="Ca2+")
        g_ca_sit = activity.gamma(2, 1.5, "sit", 25.0, species="Ca2+")
        self.assertTrue(0.1 < g_ca_davies < 0.5)
        self.assertTrue(0.05 < g_ca_sit < 1.0)
        k_eff = activity.effective_k(1.5e10, 2, -4, -2, 0.2, "davies", 25.0, sp_m="Ca2+", sp_l="Y4-", sp_ml="MY2-")
        self.assertLess(k_eff, 1.5e10)

        # 3. acid_ph & sensor shift vs ideal (off-equivalence acid region under Davies & equivalence under SIT)
        ph_ideal_eq = acid_ph(50, 20, 100, 10)
        self.assertAlmostEqual(ph_ideal_eq, 7.0, places=6)
        ph_ideal_acid = acid_ph(50, 20, 100, 5)
        ph_davies_acid = acid_ph(50, 20, 100, 5, ionic_strength=0.2, activity_model="davies")
        self.assertNotAlmostEqual(ph_davies_acid, ph_ideal_acid, places=2)
        ph_sit_eq = acid_ph(50, 20, 100, 10, ionic_strength=1.5, activity_model="sit")
        self.assertNotAlmostEqual(ph_sit_eq, ph_ideal_eq, places=2)
        pM_ideal, _ = sensor("total", 2.0, 0.7, 25, 10, 5.0)
        pM_sit, _ = sensor("total", 2.0, 0.7, 25, 10, 5.0, ionic_strength=1.0, activity_model="sit")
        self.assertNotAlmostEqual(pM_ideal, pM_sit, places=2)

        # 4. Relay activity_ablation & precisionEstimate.activitySummary
        cfg_sit = checked({"profile": "acid", "activityModel": "sit", "ionicStrength": 1.2, "tempC": 25.0})
        abl = dispatch({"command": "activity_ablation", "config": cfg_sit})
        self.assertEqual(len(abl["models"]), 5)
        sit_row = next(m for m in abl["models"] if m["model"] == "sit")
        dh_row = next(m for m in abl["models"] if m["model"] == "debye_huckel")
        pitzer_row = next(m for m in abl["models"] if m["model"] == "pitzer")
        self.assertTrue(sit_row["applicable"])
        self.assertTrue(pitzer_row["applicable"])
        self.assertFalse(dh_row["applicable"])  # I=1.2 M exceeds DH 0.1 M limit
        prec = estimate_precision(cfg_sit)
        self.assertIn("activitySummary", prec)
        self.assertEqual(prec["activitySummary"]["model"], "sit")

        # 5. Pitzer high-salt (I=2.0 M), first-principles EDTA alpha_Y4 & conditional K, Gran endpoint, & UV-Vis stray light
        from endpoint import gran_endpoint
        from optics import optics as run_optics

        g_ca_pitzer = activity.gamma(2, 2.0, "pitzer", 25.0, species="Ca2+")
        self.assertTrue(0.05 < g_ca_pitzer < 2.0)
        alpha10 = activity.edta_alpha_y4(10.0, 0.0, "ideal", 25.0)
        alpha12 = activity.edta_alpha_y4(12.0, 0.0, "ideal", 25.0)
        self.assertAlmostEqual(alpha10, 0.299, delta=0.01)
        self.assertGreater(alpha12, 0.95)
        k_ca_10 = activity.conditional_edta_k("Ca2+", 10.0, 0.2, "davies", 25.0)
        k_mg_10 = activity.conditional_edta_k("Mg2+", 10.0, 0.2, "davies", 25.0)
        self.assertGreater(k_ca_10, k_mg_10)

        # Gran (1952) linearization recovers exact 10.000 mL equivalence point on 0.2 mL coarse grid
        trace = [(round(v * 0.2, 3), acid_ph(50.0, 20.0, 100.0, v * 0.2)) for v in range(1, 80)]
        gran = gran_endpoint(trace, v0=20.0, kw_eff=1e-14)
        self.assertTrue(gran["accepted"])
        self.assertAlmostEqual(gran["estimate"], 10.0, places=3)

        # Optional UV-Vis strayLight induces realistic negative absorbance curvature at high absorbance
        c_uv_clean = checked({"profile": "iron", "scenario": "ideal", "path": 20, "fe": 60})
        c_uv_stray = checked({"profile": "iron", "scenario": "ideal", "path": 20, "fe": 60, "strayLight": 0.01})
        o_clean = run_optics(c_uv_clean, "forecast", 0, "fe", 60.0, prepare(c_uv_clean, "forecast"))
        o_stray = run_optics(c_uv_stray, "forecast", 0, "fe", 60.0, prepare(c_uv_stray, "forecast"))
        self.assertLess(o_stray["sample"][1], o_clean["sample"][1])

    def test_vector_store_three_partitions_and_closed_loop_iteration(self):
        import tempfile
        from relay import dispatch

        with tempfile.TemporaryDirectory() as tmp:
            db = str(Path(tmp) / "vectors.db")
            doc_file = Path(tmp) / "gb_calcium.txt"
            doc_file.write_text(
                "国家标准 GB 补钙制剂钙离子 EDTA 络合滴定测定方法。高 pH 12 掩蔽镁离子干扰，使用钙指示剂终点。",
                encoding="utf-8",
            )
            # 1. Add user standard vs online literature (strictly isolated)
            u_res = dispatch(
                {
                    "command": "vector_add_pdf",
                    "collection": "user_standards",
                    "path": str(doc_file),
                    "title": "企业标准 · 钙片 EDTA 络合滴定",
                    "note": "优先采用 pH 12 钙指示剂",
                    "tags": ["EDTA", "补钙制剂"],
                    "storePath": db,
                }
            )
            self.assertTrue(u_res["ok"])
            o_res = dispatch(
                {
                    "command": "vector_add_pdf",
                    "collection": "online_literature",
                    "title": "在线文献 · 水样铁光度法",
                    "text": "硫氰酸盐显色光度法测定水样中三价铁，峰位 450 nm。",
                    "storePath": db,
                }
            )
            self.assertTrue(o_res["ok"])

            # Strict partition filter
            std_only = dispatch(
                {"command": "vector_search", "query": "补钙制剂 EDTA", "collection": "user_standards", "storePath": db}
            )
            self.assertEqual(len(std_only["hits"]), 1)
            self.assertEqual(std_only["hits"][0]["collection"], "user_standards")

            lit_only = dispatch(
                {"command": "vector_search", "query": "补钙制剂 EDTA", "collection": "online_literature", "storePath": db}
            )
            self.assertTrue(all(h["collection"] == "online_literature" for h in lit_only["hits"]))

            # 2. Closed-loop iterate_method saves lesson to iteration_lessons and evolves method
            base_cfg = checked({"profile": "acid", "task": "高盐废液强酸滴定", "matrix": "高盐废液"})
            it_res = dispatch(
                {
                    "command": "iterate_method",
                    "config": base_cfg,
                    "issue": "高盐基质导致终点偏移且电极响应滞后",
                    "boundaryCondition": "背景 NaCl 浓度约 1.0 mol/L",
                    "methodNote": "v2 启用 SIT 高盐活度模型并延长混匀时间",
                    "storePath": db,
                }
            )
            self.assertTrue(it_res["ok"])
            self.assertEqual(it_res["parentVersion"], 1)
            self.assertEqual(it_res["newVersion"], 2)
            self.assertEqual(it_res["config"]["activityModel"], "sit")
            self.assertEqual(it_res["methodNote"], "v2 启用 SIT 高盐活度模型并延长混匀时间")
            self.assertEqual(len(it_res["iterationHistory"]), 1)
            self.assertEqual(it_res["parentFlag"]["childVersion"], 2)
            self.assertEqual(len(it_res["parentKnownIssues"]), 1)
            self.assertEqual(it_res["design"]["parentVersion"], 1)

            # Lesson is searchable in iteration_lessons
            les_hits = dispatch(
                {"command": "vector_search", "query": "高盐 终点偏移", "collection": "iteration_lessons", "storePath": db}
            )["hits"]
            self.assertEqual(len(les_hits), 1)
            self.assertEqual(les_hits[0]["collection"], "iteration_lessons")

            # 3. auto_design at propose retrieves vectorContext automatically
            r_ctx = turn(
                dict(
                    config=checked({"task": "补钙制剂 EDTA 测定，高盐终点偏移", "matrix": "补钙制剂固体"}),
                    mode="llm",
                    autonomous=True,
                    storePath=db,
                )
            )
            vc = r_ctx["state"]["vectorContext"]
            self.assertTrue(vc["userStandards"])
            self.assertTrue(vc["iterationLessons"])

            # 4. vector_list & vector_delete
            listed = dispatch({"command": "vector_list", "collection": "all", "storePath": db})["items"]
            self.assertEqual(len(listed), 3)
            del_res = dispatch({"command": "vector_delete", "id": o_res["id"], "storePath": db})
            self.assertTrue(del_res["deleted"])
            listed_after = dispatch({"command": "vector_list", "collection": "all", "storePath": db})["items"]
            self.assertEqual(len(listed_after), 2)

            # 5. Scanned OCR detection + ocrText fallback + vector_archive_run + 3-collection retrieval
            tiny_scan = Path(tmp) / "scanned_std.txt"
            tiny_scan.write_text("扫描件", encoding="utf-8")
            scan_res = dispatch(
                {
                    "command": "vector_add_pdf",
                    "collection": "user_standards",
                    "path": str(tiny_scan),
                    "title": "扫描版国标",
                    "storePath": db,
                }
            )
            self.assertTrue(scan_res["needsOcr"])
            self.assertEqual(scan_res["scannedPages"], 1)
            ocr_res = dispatch(
                {
                    "command": "vector_add_pdf",
                    "collection": "user_standards",
                    "path": str(tiny_scan),
                    "title": "扫描版国标（已校对）",
                    "ocrText": "高盐海水钙镁络合滴定标准方法，使用 SIT 活度修正与 EDTA 滴定。",
                    "storePath": db,
                }
            )
            self.assertFalse(ocr_res["needsOcr"])
            self.assertTrue(ocr_res["ocrUsed"])

            arch_res = dispatch(
                {
                    "command": "vector_archive_run",
                    "method": "M25",
                    "sample": "S-09",
                    "matrix": "高盐海水",
                    "summary": "EDTA 滴定回收率 99.4%，RSD 0.18%",
                    "issues": "轻微终点滞后，已延长混匀时间",
                    "storePath": db,
                }
            )
            self.assertTrue(arch_res["ok"])
            self.assertEqual(arch_res["collection"], "iteration_lessons")

            # Add an online_literature item and verify 3-collection vectorContext in recommend_routine
            dispatch(
                {
                    "command": "vector_add_pdf",
                    "collection": "online_literature",
                    "title": "SIT 高盐活度文献",
                    "text": "IUPAC-NEA SIT 活度模型在高盐海水 EDTA 滴定中的应用。",
                    "storePath": db,
                }
            )
            rec_ctx = dispatch(
                {
                    "command": "recommend_routine",
                    "methods": [
                        dict(index=0, name="EDTA 滴定", method="M25", status="verified", reusable=True, volume=20, maxErrorPct=0.2, rsdPct=0.1, minutes=2.0)
                    ],
                    "goal": "precise",
                    "sampleMl": 100,
                    "sampleNote": "高盐海水 EDTA 滴定",
                    "storePath": db,
                }
            )
            self.assertTrue(rec_ctx["ok"])
            self.assertTrue(rec_ctx["vectorContext"]["userStandards"])
            self.assertTrue(rec_ctx["vectorContext"]["iterationLessons"])
            self.assertTrue(rec_ctx["vectorContext"]["onlineLiterature"])


if __name__ == "__main__":
    unittest.main()
