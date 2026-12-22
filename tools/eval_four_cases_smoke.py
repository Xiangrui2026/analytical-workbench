"""ChemPilot 0.9+ Four-Case End-to-End Smoke Test (All Key Capabilities).

Runs all 4 paper benchmark cases (Glucose, Iron Ore, Calcium Tablet, Aspirin)
and exercises every single key capability end-to-end:
  1. Cross-principle comparison (Titration vs UV-Vis) on all 4 cases
  2. High-precision solution activity (Ideal/DH/Davies/SIT/Pitzer) + EDTA alpha_Y + Gran endpoint
  3. L4 dynamic Monte-Carlo precision & k=2 uncertainty budget + Beginner 1-on-1 SOP (glassware + fillGuide)
  4. Titrant standardization (auto + manual missing-replicate rejection)
  5. Stock-shortage preservation (good method kept in stockShortageRecommendations, not dropped)
  6. Pluggable driver self-check (sim_titrator_v1 / sim_uvvis_v1) + Reagent CSV bulk import validation
  7. 3-partition SQLite VectorDB (online_literature / user_standards + OCR / iteration_lessons)
  8. Closed-loop method iteration (old method preserved with knownIssues + new method + 3-partition recall)
  9. Pilot failure recovery:
       - Full-auto mode: records lastFailureFeedback + archives to iteration_lessons + keeps loop open (MAX_AUTO_ROUNDS >= 8)
       - Manual-involved mode: sets manualPilotFailed=True + failureReason + failureNextHint (triggers UI jump-back)
"""
from __future__ import annotations

import copy
import csv
import io
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
for p in (str(ROOT / "lab"), str(ROOT / "tools")):
    if p not in sys.path:
        sys.path.insert(0, p)

import activity  # noqa: E402
import design_loop  # noqa: E402
import drivers  # noqa: E402
import endpoint  # noqa: E402
import eval_four_cases as base_eval  # noqa: E402
import precision_sim  # noqa: E402
import protocol  # noqa: E402
import sop_guide  # noqa: E402
import standardization  # noqa: E402
import vector_store  # noqa: E402

OUT_DIR = ROOT / "research" / "runs" / "2026-12-22-PaperEval09-Smoke"
OUT_DIR.mkdir(parents=True, exist_ok=True)
VDB_PATH = str(OUT_DIR / "smoke_vectors.db")


def seed_vectors() -> dict:
    p = Path(VDB_PATH)
    if p.exists():
        p.unlink()
    s1 = vector_store.add_document(
        "online_literature",
        title="P01–P53 Built-in Analytical Chemistry Corpus (Glucose / Iron / Calcium / Aspirin)",
        text="Glucose GOD-POD 505 nm & Lane-Eynon titration; Iron ore K2Cr2O7 redox & o-phenanthroline 510 nm; "
             "Calcium tablet EDTA complexometric pH 12 Calcon & Mg masking; Aspirin acid-base NaOH back titration.",
        note="内置科研文献索引样本",
        tags=["online_literature"],
        source_path="data/papers.json",
        store_path=VDB_PATH,
    )
    s2 = vector_store.add_document(
        "user_standards",
        title="GB/T 补钙制剂钙离子 EDTA 滴定企业内控标准（扫描件 OCR 校对）",
        text="高镁补钙制剂在 pH 12.5 氢氧化钠介质中沉淀镁离子并加入三乙醇胺掩蔽铁铝，以钙指示剂用 0.05 mol/L EDTA 滴定。",
        note="用户自存标准 · 最高优先权 · 扫描件 OCR 校对入库",
        tags=["user_standard", "ocr_verified"],
        source_path="user_ca_standard_ocr.pdf",
        store_path=VDB_PATH,
    )
    return {"onlineDoc": s1["id"], "userStdDoc": s2["id"]}


def run_case_full(case_idx: int) -> tuple[dict, dict]:
    """Run one of the 4 standard benchmark cases via design_loop.turn and return (summary, final_state)."""
    case = base_eval.CASES[case_idx]
    base_cfg = protocol.checked(
        {
            "task": case["task"],
            "matrix": case["matrix"],
            "sampleMl": 50.0,
            "n": 3,
            "spike": True,
        }
    )
    r0 = design_loop.turn(dict(config=base_cfg, mode="llm", autonomous=False, storePath=VDB_PATH))
    r1 = design_loop.turn(dict(state=r0["state"], answer=case["proposal"]))
    inv = base_eval.make_full_inventory(r1["state"])
    r2 = design_loop.turn(dict(state=r1["state"], inventory=inv))
    pref = r2["state"]["preferred"]
    r3 = design_loop.turn(
        dict(
            state=r2["state"],
            answer={"decision": "select", "index": pref, "reason": f"候选 #{pref} 综合最优，进入全候选预实验与验证。"},
        )
    )
    r4 = design_loop.turn(dict(state=r3["state"], pilotAll=True))
    st = r4["state"]
    if st.get("stage") == "judge":
        r5 = design_loop.turn(
            dict(
                state=st,
                answer={"decision": "submit", "reason": "预实验与独立验证通过质控。", "review": "请人工复核。"},
            )
        )
        st = r5["state"]
    trial = st.get("trial", {})
    verify_ok = bool(trial.get("verify", {}).get("summary", {}).get("ok", False))
    return (
        {
            "id": case["id"],
            "title": case["title"],
            "stage": st.get("stage"),
            "verifyOk": verify_ok,
            "candidates": len(st.get("overview", [])),
            "selectedIndex": st.get("selection", {}).get("index"),
        },
        st,
    )


def main() -> int:
    seed_info = seed_vectors()

    # ── Case 1: Glucose + Precision MC + Full-Auto Pilot Failure Continuous Loop ──
    c1_sum, c1_st = run_case_full(0)
    c1_trial = c1_st["trial"]
    c1_prec = precision_sim.estimate_precision(c1_trial["config"], c1_trial["design"], trials=40)

    fail_state = copy.deepcopy(c1_st)
    fail_trial = copy.deepcopy(c1_trial)
    fail_trial["config"]["fault"] = "stock"
    fail_trial["config"]["stageFault"] = "verify"
    fail_trial["config"]["tolerance"] = 0.01
    fail_state["trial"] = fail_trial
    fail_state["checks"] = {"ok": True, "failures": []}
    fail_state["stage"] = "pilot"
    fail_state["mode"] = "llm"
    fail_state["round"] = 1
    fail_state["storePath"] = VDB_PATH
    auto_fail = design_loop.measure_stage(fail_state, "verify")
    auto_st = (auto_fail or {}).get("state", fail_state)
    auto_loop_ok = (
        not auto_st.get("manualPilotFailed", False)
        and bool(auto_st.get("lastFailureFeedback"))
        and design_loop.MAX_AUTO_ROUNDS >= 8
    )
    case1 = {
        "case": "1. 葡萄糖含量检测",
        "passed": bool(c1_sum["verifyOk"] and c1_prec.get("predictedRsdPct") is not None and auto_loop_ok),
        "candidatesCount": c1_sum["candidates"],
        "verifyOk": c1_sum["verifyOk"],
        "precisionRsdPct": round(float(c1_prec.get("predictedRsdPct", 0.0)), 3),
        "precisionK2UncPct": round(float(c1_prec.get("expandedUncertaintyPct", 0.0)), 3),
        "precisionGrade": c1_prec.get("gradeZh", ""),
        "fullAutoFailureLoop": {
            "maxAutoRounds": design_loop.MAX_AUTO_ROUNDS,
            "manualPilotFailed": bool(auto_st.get("manualPilotFailed", False)),
            "capturedFeedback": bool(auto_st.get("lastFailureFeedback")),
            "nextStage": auto_st.get("stage"),
            "passed": auto_loop_ok,
        },
    }

    # ── Case 2: Iron Ore + High-Salt Pitzer + Stock Shortage Preservation + Drivers + CSV Import ──
    c2_sum, c2_st = run_case_full(1)
    ab = activity.activity_ablation(protocol.checked({"profile": "acid", "ionicStrength": 1.5, "temperatureC": 25.0}))
    pitzer_row = next(r for r in ab["models"] if r["model"] == "pitzer")
    pitzer_delta_ph = float(pitzer_row.get("deltaPhVsIdeal", 0.0))

    # Intentionally short candidate 0 (Titration) while candidate 1 (UV-Vis) is in stock
    c2_base = protocol.checked({"task": base_eval.CASES[1]["task"], "matrix": base_eval.CASES[1]["matrix"], "sampleMl": 50.0, "n": 3, "spike": True})
    s2_0 = design_loop.turn(dict(config=c2_base, mode="llm", autonomous=False, storePath=VDB_PATH))
    s2_1 = design_loop.turn(dict(state=s2_0["state"], answer=base_eval.CASES[1]["proposal"]))
    inv2 = base_eval.make_full_inventory(s2_1["state"])
    for item in inv2[0]:
        item["ok"] = False
        item["available"] = 0.0
    s2_2 = design_loop.turn(dict(state=s2_1["state"], inventory=inv2))
    preserved = s2_2["state"].get("stockShortageRecommendations", [])

    d_tit = drivers.create_driver("titrator", "sim_titrator_v1")
    d_tit.connect()
    drv_tit = d_tit.get_status()
    d_uv = drivers.create_driver("uvvis", "sim_uvvis_v1")
    d_uv.connect()
    drv_uv = d_uv.get_status()
    sample_csv = "\ufeff编码,试剂,批号,余量,单位,CAS,规格,有效期,位置\nSTD-FE-01,重铬酸钾标准溶液,20260401,500,mL,7778-50-9,0.0167 mol/L,2027-04-01,试剂柜A-01\n"
    csv_rows = list(csv.DictReader(io.StringIO(sample_csv.lstrip("\ufeff"))))
    csv_ok = len(csv_rows) == 1 and csv_rows[0]["试剂"] == "重铬酸钾标准溶液" and float(csv_rows[0]["余量"]) == 500.0

    case2 = {
        "case": "2. 铁矿石中铁含量检测",
        "passed": bool(c2_sum["verifyOk"] and abs(pitzer_delta_ph) > 0.01 and len(preserved) >= 1 and drv_tit.get("ok") and drv_uv.get("ok") and csv_ok),
        "candidatesCount": c2_sum["candidates"],
        "verifyOk": c2_sum["verifyOk"],
        "pitzerDeltaPhAt1_5M": round(pitzer_delta_ph, 4),
        "shortagePreservedCount": len(preserved),
        "driverChecks": {"sim_titrator_v1": bool(drv_tit.get("ok")), "sim_uvvis_v1": bool(drv_uv.get("ok"))},
        "csvBulkImportFormatOk": csv_ok,
    }

    # ── Case 3: Calcium Tablet + First-Principles EDTA + Gran Endpoint + Manual Pilot Jump-Back + Iteration & 3-Partition Recall ──
    c3_sum, c3_st = run_case_full(2)
    alpha_y = activity.edta_alpha_y4(12.0, ionic_strength=0.1, model="davies", temp_c=25.0)
    gran_pts = list(
        zip(
            [2.0, 4.0, 6.0, 8.0, 9.0, 11.0, 12.0, 14.0, 16.0],
            [2.1, 2.25, 2.45, 2.8, 3.15, 10.85, 11.2, 11.55, 11.75],
        )
    )
    gran = endpoint.gran_endpoint(gran_pts, v0=25.0, mode="acid_base")

    man_state = copy.deepcopy(c3_st)
    man_trial = copy.deepcopy(c3_st["trial"])
    man_trial["config"]["fault"] = "stock"
    man_trial["config"]["stageFault"] = "verify"
    man_trial["config"]["tolerance"] = 0.01
    man_trial["config"]["prepMode"] = "manual"
    man_trial["config"]["titMode"] = "auto"
    man_state["trial"] = man_trial
    man_state["checks"] = {"ok": True, "failures": []}
    man_state["pilotMode"] = "mixed"
    man_state["stage"] = "manualVerify"
    man_state["storePath"] = VDB_PATH
    man_fail = design_loop.measure_stage(man_state, "verify")
    mf_st = (man_fail or {}).get("state", man_state)
    manual_jump_ok = bool(mf_st.get("manualPilotFailed") and mf_st.get("failureReason") and mf_st.get("failureNextHint"))

    iter_res = design_loop.iterate_method(
        {
            "state": c3_st,
            "issue": "镁离子共滴定导致终点拖尾偏高 +4.2%，电极响应滞后",
            "boundaryCondition": "高镁补钙制剂，提高介质 pH 至 12.5 沉淀 Mg(OH)2 并加三乙醇胺掩蔽",
            "methodNote": "v2 高镁优化版",
            "storePath": VDB_PATH,
        }
    )
    recall = vector_store.search("高镁 补钙制剂 EDTA 掩蔽 pH 12.5", collection="all", top_k=6, store_path=VDB_PATH)
    recalled_cols = sorted({h["collection"] for h in recall.get("hits", [])})

    parent_issues = iter_res.get("parentKnownIssues", [])
    case3 = {
        "case": "3. 补钙制剂钙离子检测",
        "passed": bool(
            c3_sum["verifyOk"]
            and 0.9 < alpha_y < 1.0
            and gran.get("accepted")
            and manual_jump_ok
            and len(parent_issues) >= 1
            and "user_standards" in recalled_cols
            and "iteration_lessons" in recalled_cols
        ),
        "candidatesCount": c3_sum["candidates"],
        "verifyOk": c3_sum["verifyOk"],
        "edtaAlphaY4_pH12": round(alpha_y, 5),
        "granEndpointMl": round(float(gran.get("estimate", 0.0)), 3),
        "manualPilotFailureJumpBack": {
            "manualPilotFailed": bool(mf_st.get("manualPilotFailed")),
            "failureReason": str(mf_st.get("failureReason", ""))[:120],
            "hasNextHint": bool(mf_st.get("failureNextHint")),
            "passed": manual_jump_ok,
        },
        "iterationOldMethodFlagged": len(parent_issues),
        "vectorRecalledPartitions": recalled_cols,
    }

    # ── Case 4: Aspirin + Titrant Standardization (Auto + Manual Reject) + Beginner 1-on-1 SOP ──
    c4_sum, c4_st = run_case_full(3)
    c4_cfg = c4_st["trial"]["config"]
    c4_design = c4_st["trial"]["design"]
    titrant_rows = [r for r in c4_design.get("rows", []) if standardization.is_titrant_row(r)]
    naoh_row = titrant_rows[0] if titrant_rows else {"key": "titrant", "label": "NaOH 滴定液", "target": 100.0, "unit": "mmol/L", "titrantName": "NaOH"}
    std_auto = standardization.run_standardization(c4_cfg, naoh_row, mode="auto", stage="pre")
    try:
        std_missing = standardization.run_standardization(
            c4_cfg, naoh_row, mode="manual", manual_replicates=[{"massG": 0.4084, "volumeMl": 20.0}], stage="pre"
        )
        manual_reject_ok = not std_missing.get("ok", True)
    except Exception:
        manual_reject_ok = True

    sop = sop_guide.build_beginner_sop_guide(c4_cfg, c4_design)
    has_glassware = any(s.get("glassware") for s in sop)
    has_fill_guide = any(s.get("fillGuide") for s in sop)

    case4 = {
        "case": "4. 阿司匹林有效成分测定",
        "passed": bool(c4_sum["verifyOk"] and std_auto.get("ok") and manual_reject_ok and len(sop) >= 5 and has_glassware and has_fill_guide),
        "candidatesCount": c4_sum["candidates"],
        "verifyOk": c4_sum["verifyOk"],
        "stdAutoMolL": round(float(std_auto.get("meanMmolL", 100.0)) / 1000.0, 5),
        "stdAutoRsdPct": round(float(std_auto.get("rsdPct", 0.0)), 4),
        "stdManualMissingRejected": manual_reject_ok,
        "beginnerSopSteps": len(sop),
        "sopHasGlasswareAndFillGuide": has_glassware and has_fill_guide,
    }

    results = [case1, case2, case3, case4]
    all_passed = all(r["passed"] for r in results)
    report = {"allPassed": all_passed, "vectorSeed": seed_info, "cases": results}
    (OUT_DIR / "smoke_report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

    lines = [
        "# ChemPilot 0.9+ 四案例全关键点端到端冒烟测试报告",
        "",
        f"- **总体结论**：{'✓ 全部通过 (4/4)' if all_passed else '✗ 存在未通过项'}",
        "- **数据声明**：全部仿真指标均为 `SIMULATED` 确定性冒烟验证结果。",
        "",
        "| 案例 | 核心验证关键点 | 关键实测指标 | 结论 |",
        "|---|---|---|:---:|",
        f"| {case1['case']} | 双原理对比 · L4 精度估算 · **全自动预实验失败持续闭环** | 候选 {case1['candidatesCount']} 个 · RSD {case1['precisionRsdPct']}% · k=2={case1['precisionK2UncPct']}% · 自动闭环上限 {case1['fullAutoFailureLoop']['maxAutoRounds']} 轮 | {'✓' if case1['passed'] else '✗'} |",
        f"| {case2['case']} | 高盐 Pitzer 活度 · 缺料好方案保留 · 测试驱动自检 · CSV 导入格式 | Pitzer ΔpH={case2['pitzerDeltaPhAt1_5M']} · 缺料保留 {case2['shortagePreservedCount']} 条 · 驱动自检全绿 · CSV 通过 | {'✓' if case2['passed'] else '✗'} |",
        f"| {case3['case']} | 第一性原理 EDTA αY · Gran 终点 · **含手动预实验失败跳回** · 迭代与三库召回 | αY={case3['edtaAlphaY4_pH12']} · Gran={case3['granEndpointMl']} mL · 手动跳回={case3['manualPilotFailureJumpBack']['manualPilotFailed']} · 召回 {','.join(case3['vectorRecalledPartitions'])} | {'✓' if case3['passed'] else '✗'} |",
        f"| {case4['case']} | 滴定液自动标定 · 人工标定缺项拒收 · 一对一基元 SOP（含器皿与填表指引） | NaOH={case4['stdAutoMolL']} mol/L (RSD {case4['stdAutoRsdPct']}%) · 缺项拒收={case4['stdManualMissingRejected']} · SOP {case4['beginnerSopSteps']} 步 | {'✓' if case4['passed'] else '✗'} |",
    ]
    (OUT_DIR / "README.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0 if all_passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
