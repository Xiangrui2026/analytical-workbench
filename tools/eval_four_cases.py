"""Reproducible ChemPilot 0.8 automated benchmark runner for 4 analytical cases.

Runs the real ChemPilot 0.8 engine (lab/design_loop.py, lab/standardization.py,
lab/precision_sim.py, lab/instruments.py, lab/measurement.py, lab/lineage.py)
end-to-end on:
  1. Glucose (葡萄糖含量检测)
  2. Iron ore Fe (铁矿石中铁含量检测)
  3. Calcium supplement Ca2+ (补钙制剂中钙离子含量检测)
  4. Aspirin / Acetylsalicylic acid (阿司匹林有效成分测定)

All numerical results are produced directly by the ChemPilot 0.8 simulation
engine and explicitly tagged SIMULATED / SIMULATED_DYNAMIC_MC. No numbers are
fabricated. Saves raw JSON traces, CSV summary, and Markdown tables for paper
drafting into `research/runs/2026-12-22-PaperEval08/`.
"""

from __future__ import annotations

import csv
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "lab"))

import assay_design  # noqa: E402
import design_loop  # noqa: E402
import instruments  # noqa: E402
import lineage  # noqa: E402
import measurement  # noqa: E402
import protocol  # noqa: E402
import standardization  # noqa: E402

OUT_DIR = ROOT / "research" / "runs" / "2026-12-22-PaperEval08"
OUT_DIR.mkdir(parents=True, exist_ok=True)

CASES = [
    {
        "id": "C1_glucose",
        "title": "1. 葡萄糖含量检测（液样）",
        "task": "葡萄糖含量检测方法，准确测定溶液中的葡萄糖含量，同时设计光度法和滴定法进行比较",
        "matrix": "含葡萄糖的水溶液试样（澄清过滤）",
        "sampleMl": 500.0,
        "reuseNote": "新批次样品颜色略深且急需出结果，样量 120 mL",
        "proposal": {
            "decision": "propose",
            "profile": "composed",
            "goal": "balanced",
            "reason": "葡萄糖为典型还原糖，设计 DNS/酶法 UV-Vis 外标光度法（M24）与间接碘量氧化还原滴定法（M25）及手机比色（M26）同台比较。",
            "assays": [
                {
                    "name": "葡萄糖",
                    "kind": "curve",
                    "photometryType": "chromogenic",
                    "wavelengthNm": 540,
                    "reagent": "3,5-二硝基水杨酸（DNS）显色剂",
                    "unit": "g/L",
                    "estimate": 15.0,
                    "top": 2.0,
                    "method": "DNS 显色分光光度法（540 nm）测定还原糖葡萄糖",
                }
            ],
            "strategy": {
                "qualitative": "对照空白及葡萄糖标准液在 540 nm 的特征显色峰确认响应。",
                "screening": "可采用手机同框标准色卡初筛，临界样转 UV-Vis 或滴定确认。",
                "quantitative": "比较 DNS 显色 UV-Vis 外标（M24）与碘量氧化还原滴定（M25）的偏差、精密度与耗时。",
                "interference": "核查维生素 C、果糖及其他还原性物质干扰，必要时采用葡萄糖氧化酶法提高选择性。",
                "confirmation": "以独立核查样（45% FS）与处理前加标回收（+15% FS）确认。",
            },
            "workflow": {
                "sampling": "混匀后独立分样，低温避光保存，防止微生物发酵降解。",
                "preservation": "4 ℃ 冷藏并在 24 h 内完成测定。",
                "pretreatment": "离心或 0.45 µm 滤膜过滤去除悬浮物，按稀释倍数定量稀释。",
                "quality": "每批设试剂空白、独立核查样与处理前加标，RSD ≤ 2%。",
                "reporting": "以原液 g/L 报告，注明模拟情景假设。",
            },
            "candidates": [
                {
                    "name": "DNS 显色 UV-Vis 外标（15×稀释）",
                    "parameters": {
                        "kind": "curve",
                        "photometryType": "chromogenic",
                        "wavelengthNm": 540.0,
                        "reagent": "3,5-二硝基水杨酸（DNS）显色剂",
                        "dilution": 15.0,
                        "top": 2.0,
                    },
                },
                {
                    "name": "碘量法氧化还原滴定（M25）",
                    "parameters": {
                        "kind": "titration",
                        "titrationType": "redox",
                        "titrantName": "碘/硫代硫酸钠标准滴定液",
                        "endpoint": "淀粉指示剂蓝色恰好褪去并保持 30 s",
                        "equivalent": 90.08,
                        "aliquot": 5.0,
                        "titrant": 100.0,
                    },
                },
                {
                    "name": "Smart Color 手机比色快检（M26）",
                    "parameters": {
                        "kind": "colorimetric",
                        "reagent": "DNS 显色体系",
                        "colorChannel": "auto",
                        "dilution": 15.0,
                        "top": 2.0,
                        "threshold": 12.0,
                        "retestHalfWidth": 1.8,
                    },
                },
            ],
            "evaluationRepeats": 5,
        },
    },
    {
        "id": "C2_iron_ore",
        "title": "2. 铁矿石中铁含量检测（固体称样提取）",
        "task": "铁矿石中铁含量检测方法，固体矿石酸溶提取后准确测定全铁含量，同时设计滴定法与 UV-Vis 光度法比较",
        "matrix": "铁矿石固体粉末（过 100 目筛）",
        "sampleMl": 50.0,
        "reuseNote": "新矿样含硅酸盐微浊，需要高精度仲裁结果",
        "proposal": {
            "decision": "propose",
            "profile": "composed",
            "goal": "precise",
            "reason": "铁矿石全铁含量高，设计重铬酸钾氧化还原滴定（M25）与邻菲罗啉显色 UV-Vis 光度法（M24）对比精度与适用范围。",
            "assays": [
                {
                    "name": "全铁 (Fe)",
                    "kind": "titration",
                    "sampleState": "solid",
                    "titrationType": "redox",
                    "titrantName": "重铬酸钾 (K2Cr2O7) 标准滴定液",
                    "endpoint": "二苯胺磺酸钠由无色变为稳定紫红色（30 s）",
                    "equivalent": 55.845,
                    "unit": "g/100 g",
                    "estimate": 52.0,
                    "method": "酸溶还原-重铬酸钾滴定法测定铁矿石全铁（以 Fe 计）",
                }
            ],
            "strategy": {
                "qualitative": "酸溶消解后以邻菲罗啉显色或电位突跃确认铁存在。",
                "screening": "低品位矿样可先用显色比色分档初筛。",
                "quantitative": "高品位全铁优选重铬酸钾氧化还原滴定（M25），并与大倍数稀释邻菲罗啉 UV-Vis（M24）对照。",
                "interference": "核查 Cu、V、Cr 及还原剂 SnCl2 过量干扰，加硫磷混酸掩蔽 Fe(III) 降低电位。",
                "confirmation": "以独立铁标准核查样与加标回收确认消解与测定准确度。",
            },
            "workflow": {
                "sampling": "缩分破碎并过 100 目筛，105 ℃ 烘干 2 h 后干燥器冷却称样。",
                "preservation": "密封干燥保存，防止吸潮氧化。",
                "pretreatment": "准确称取矿粉，HCl 加热溶解并定容过滤，定量移取试液。",
                "quality": "全程空白、独立核查与 3 水平验证，RSD ≤ 1.5%。",
                "reporting": "以干基质量分数 g/100 g（%）报告，注明为模拟情景。",
            },
            "candidates": [
                {
                    "name": "重铬酸钾氧化还原滴定（M25 · 0.25 g 称样）",
                    "parameters": {
                        "kind": "titration",
                        "titrationType": "redox",
                        "titrantName": "K2Cr2O7 标准滴定液",
                        "endpoint": "二苯胺磺酸钠变紫红保持 30 s",
                        "equivalent": 55.845,
                        "sampleMassG": 0.25,
                        "extractMl": 100.0,
                        "aliquot": 25.0,
                        "titrant": 60.0,
                    },
                },
                {
                    "name": "邻菲罗啉 UV-Vis 光度法（M24 · 510 nm）",
                    "parameters": {
                        "kind": "curve",
                        "photometryType": "chromogenic",
                        "wavelengthNm": 510,
                        "reagent": "盐酸羟胺 + 邻菲罗啉显色体系",
                        "sampleMassG": 0.1,
                        "extractMl": 100.0,
                        "dilution": 150.0,
                        "top": 6.0,
                    },
                },
            ],
            "evaluationRepeats": 5,
        },
    },
    {
        "id": "C3_calcium_tablet",
        "title": "3. 补钙制剂中钙离子含量检测（固体片剂）",
        "task": "补钙制剂中钙离子含量检测方法，需要高精度，同时设计 EDTA 络合滴定法与显色 UV-Vis 光度法进行比较",
        "matrix": "补钙制剂固体片剂（碳酸钙/柠檬酸钙研细）",
        "sampleMl": 50.0,
        "reuseNote": "这批钙片含少量镁辅料且微浊，优先保证高精度",
        "proposal": {
            "decision": "propose",
            "profile": "composed",
            "goal": "precise",
            "reason": "补钙片剂钙含量高，设计 pH 12 选择性 EDTA 络合滴定（M25）与偶氮胂 III/邻甲酚酞络合酮 UV-Vis 光度法（M24）对比。",
            "assays": [
                {
                    "name": "钙离子 (Ca2+)",
                    "kind": "titration",
                    "sampleState": "solid",
                    "titrationType": "complexometric",
                    "titrantName": "EDTA 标准滴定液",
                    "endpoint": "钙指示剂由紫红色变为纯蓝色保持 30 s（pH 12）",
                    "equivalent": 40.078,
                    "unit": "mg/tablet",
                    "estimate": 300.0,
                    "method": "酸溶提取-pH 12 EDTA 络合滴定法测定补钙制剂钙含量",
                }
            ],
            "strategy": {
                "qualitative": "以钙指示剂在 pH 12 下的络合变色与标准钙核查确认。",
                "screening": "现场快检可辅以显色比色分档。",
                "quantitative": "比较 pH 12 EDTA 络合滴定（M25）与邻甲酚酞络合酮 UV-Vis 光度法（M24）。",
                "interference": "pH 12 沉淀掩蔽 Mg2+，必要时加三乙醇胺掩蔽微量 Fe3+/Al3+。",
                "confirmation": "以基准 CaCO3 标定 EDTA，并通过独立核查与加标回收验证。",
            },
            "workflow": {
                "sampling": "取 20 片精密称定求平均片重，研细混匀。",
                "preservation": "密封防潮室温保存。",
                "pretreatment": "称取相当于 1 片量的药粉，稀盐酸溶解煮沸除 CO2，冷却定容 100 mL 并过滤。",
                "quality": "设试剂空白、独立钙核查样与加标，RSD ≤ 1.5%。",
                "reporting": "以单药片含钙量 mg/tablet 报告，标明模拟情景假设。",
            },
            "candidates": [
                {
                    "name": "pH 12 EDTA 络合滴定（M25）",
                    "parameters": {
                        "kind": "titration",
                        "titrationType": "complexometric",
                        "titrantName": "EDTA 标准滴定液",
                        "endpoint": "钙指示剂由紫红变纯蓝保持 30 s",
                        "equivalent": 40.078,
                        "sampleMassG": 1.0,
                        "extractMl": 100.0,
                        "aliquot": 10.0,
                        "titrant": 100.0,
                    },
                },
                {
                    "name": "邻甲酚酞络合酮 UV-Vis 光度法（M24 · 575 nm）",
                    "parameters": {
                        "kind": "curve",
                        "photometryType": "chromogenic",
                        "wavelengthNm": 575,
                        "reagent": "邻甲酚酞络合酮-8-羟基喹啉显色体系",
                        "sampleMassG": 1.0,
                        "extractMl": 100.0,
                        "dilution": 500.0,
                        "top": 12.0,
                    },
                },
            ],
            "evaluationRepeats": 5,
        },
    },
    {
        "id": "C4_aspirin",
        "title": "4. 阿司匹林有效成分测定（固体片剂）",
        "task": "阿司匹林有效成分（乙酰水杨酸）测定方法，同时设计酸碱滴定法与 UV-Vis 紫外分光光度法进行比较",
        "matrix": "阿司匹林肠溶/普通固体片剂",
        "sampleMl": 50.0,
        "reuseNote": "大批量常规质检，希望兼顾速度与准确度",
        "proposal": {
            "decision": "propose",
            "profile": "composed",
            "goal": "balanced",
            "reason": "阿司匹林（乙酰水杨酸）既可用中性乙醇溶解后 NaOH 酸碱滴定（M25），也可用 276 nm 紫外直接光度法（M24）测定，两法同台比较。",
            "assays": [
                {
                    "name": "乙酰水杨酸（阿司匹林）",
                    "kind": "titration",
                    "sampleState": "solid",
                    "titrationType": "acid_base",
                    "titrantName": "NaOH 标准滴定液",
                    "endpoint": "酚酞指示剂由无色变为微红保持 30 s（pH 8.3）",
                    "equivalent": 180.16,
                    "unit": "mg/tablet",
                    "estimate": 100.0,
                    "method": "中性乙醇溶解-NaOH 酸碱滴定法测定乙酰水杨酸",
                }
            ],
            "strategy": {
                "qualitative": "以 276 nm 紫外特征吸收峰及 FeCl3 游离水杨酸限度检查辅助鉴别。",
                "screening": "紫外快扫可快速判别含量异常片剂。",
                "quantitative": "头对头比较 NaOH 酸碱滴定（M25，经 KHP 标定）与 276 nm 直接 UV-Vis（M24）。",
                "interference": "低温快速滴定避免酯键水解；核查游离水杨酸（303 nm）与辅料紫外吸收干扰。",
                "confirmation": "以独立对照品核查样与加标回收验证。",
            },
            "workflow": {
                "sampling": "取 20 片精密称重研细，避光防潮。",
                "preservation": "阴凉干燥避光密封，防止水解生成水杨酸。",
                "pretreatment": "称取相当于 1 片量的细粉，中性乙醇超声溶解定容 50 mL 并过滤取续滤液。",
                "quality": "NaOH 标液须以 KHP 标定，同步做中性乙醇空白对照。",
                "reporting": "以单药片有效成分含量 mg/tablet 报告，注明模拟情景假设。",
            },
            "candidates": [
                {
                    "name": "NaOH 酸碱滴定法（M25 · KHP 标定）",
                    "parameters": {
                        "kind": "titration",
                        "titrationType": "acid_base",
                        "titrantName": "NaOH 标准滴定液",
                        "endpoint": 8.3,
                        "equivalent": 180.16,
                        "sampleMassG": 0.5,
                        "extractMl": 50.0,
                        "aliquot": 25.0,
                        "titrant": 40.0,
                    },
                },
                {
                    "name": "直接紫外 UV-Vis 光度法（M24 · 276 nm）",
                    "parameters": {
                        "kind": "curve",
                        "photometryType": "uv_vis",
                        "wavelengthNm": 276,
                        "reagent": "0.1 mol/L HCl-乙醇溶剂",
                        "sampleMassG": 0.5,
                        "extractMl": 50.0,
                        "dilution": 40.0,
                        "top": 100.0,
                    },
                },
            ],
            "evaluationRepeats": 5,
        },
    },
]


def make_full_inventory(state):
    return [
        [dict(item, ok=True, available=max(10000.0, item["qty"] * 10)) for item in rec["required"]]
        for rec in state["records"]
    ]


def run_case(case):
    base = protocol.checked(
        {
            "task": case["task"],
            "matrix": case["matrix"],
            "sampleMl": case["sampleMl"],
            "n": 5,
            "spike": True,
        }
    )
    # 1. Propose
    r0 = design_loop.turn(dict(config=base, mode="llm", autonomous=False))
    r1 = design_loop.turn(dict(state=r0["state"], answer=case["proposal"]))
    assert r1["state"]["stage"] == "inventory", f"{case['id']} unexpected stage {r1['state']['stage']}"

    # 2. Inventory check
    r2 = design_loop.turn(dict(state=r1["state"], inventory=make_full_inventory(r1["state"])))
    assert r2["state"]["stage"] == "select"

    # 3. Select preferred eligible candidate
    pref = r2["state"]["preferred"]
    assert pref >= 0, f"{case['id']} no eligible candidate: {r2['state']['overview']}"
    sel_ans = {
        "decision": "select",
        "index": pref,
        "reason": f"候选 #{pref} 在偏差、精密度与耗样综合指标中表现最优，进入全候选预实验与独立验证。",
    }
    r3 = design_loop.turn(dict(state=r2["state"], answer=sel_ans))
    assert r3["state"]["stage"] == "pilot", f"{case['id']} expected pilot, got {r3['state']['stage']}"

    # 4. Run pilotAll (verifies all non-photo candidates; keeps M26 as photo_pending!)
    r4 = design_loop.turn(dict(state=r3["state"], pilotAll=True))
    state = r4["state"]
    assert state["stage"] in ("judge", "ready")

    # 5. If LLM mode at judge, submit for human review
    if state["stage"] == "judge":
        r5 = design_loop.turn(
            dict(
                state=state,
                answer={
                    "decision": "submit",
                    "reason": "预实验与 3 水平独立验证全部通过质控，提交人工复核。",
                    "review": "请核对模拟情景浓度、提取回收假设与标定记录，实样应用前需经湿实验确认。",
                },
            )
        )
        state = r5["state"]
    assert state["stage"] == "ready"

    # 6. Formal 5-replicate simulated run on the selected verified method (after simulated human approval)
    chosen_cfg = state["trial"]["config"]
    chosen_design = state["trial"]["design"]
    prep = instruments.prepare(chosen_cfg, "batch")
    runs = [measurement.run(chosen_cfg, "batch", i, prep) for i in range(chosen_cfg["n"])]
    batch_summary = measurement.summarize(chosen_cfg, runs)

    # 7. Routine reuse recommendation under the new sample condition
    verified_methods = state["verifiedMethods"]
    reuse_rec = design_loop.recommend_routine(
        verified_methods,
        goal=chosen_cfg.get("goal", "balanced"),
        sample_ml=case["sampleMl"],
        sample_note=case["reuseNote"],
    )

    result = {
        "caseId": case["id"],
        "title": case["title"],
        "engine": lineage.fingerprint(),
        "origin": "SIMULATED",
        "candidatesOverview": state["overview"],
        "verifiedMethods": [
            {
                "index": m["index"],
                "name": m["name"],
                "method": m["method"],
                "technique": m["technique"],
                "status": m["status"],
                "statusZh": m["statusZh"],
                "reusable": m["reusable"],
                "maxErrorPct": m.get("maxErrorPct"),
                "rsdPct": m.get("rsdPct"),
                "volume": m.get("volume"),
                "minutes": m.get("minutes"),
                "precisionEstimate": (m.get("design") or {}).get("precisionEstimate"),
            }
            for m in verified_methods
        ],
        "selectedMethod": {
            "index": state["selection"]["index"],
            "name": state["overview"][state["selection"]["index"]]["name"],
            "method": chosen_design["method"],
            "precisionEstimate": chosen_design.get("precisionEstimate"),
            "standardizations": prep.get("standardizations", []),
            "batchSummary": batch_summary,
            "sopStepCount": len(chosen_design.get("beginnerSopGuide", [])),
        },
        "reuseRecommendation": reuse_rec,
    }
    (OUT_DIR / f"{case['id']}.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


def main():
    all_results = []
    csv_rows = []
    for case in CASES:
        res = run_case(case)
        all_results.append(res)
        for m in res["verifiedMethods"]:
            pe = m.get("precisionEstimate") or {}
            csv_rows.append(
                {
                    "case_id": res["caseId"],
                    "case_title": res["title"],
                    "candidate": m["name"],
                    "method": m["method"],
                    "technique": m["technique"],
                    "status": m["status"],
                    "reusable": m["reusable"],
                    "verify_max_err_pct": m.get("maxErrorPct"),
                    "verify_rsd_pct": m.get("rsdPct"),
                    "mc_bias_pct": pe.get("predictedBiasPct"),
                    "mc_rsd_pct": pe.get("predictedRsdPct"),
                    "mc_U_k2_pct": pe.get("expandedUncertaintyPct"),
                    "mc_dominant_source": pe.get("dominantSourceZh", ""),
                    "volume_or_mass": m.get("volume"),
                    "minutes": m.get("minutes"),
                    "origin": "SIMULATED",
                }
            )

    csv_path = OUT_DIR / "summary.csv"
    with csv_path.open("w", newline="", encoding="utf-8-sig") as f:
        writer = csv.DictWriter(f, fieldnames=list(csv_rows[0].keys()))
        writer.writeheader()
        writer.writerows(csv_rows)

    (OUT_DIR / "all_cases.json").write_text(json.dumps(all_results, ensure_ascii=False, indent=2), encoding="utf-8")

    # Print concise paper-ready summary
    print(f"ENGINE: {lineage.fingerprint()['contract']} / {lineage.fingerprint()['digest']}")
    print(f"SAVED: {OUT_DIR}")
    for res in all_results:
        sel = res["selectedMethod"]
        bs = sel["batchSummary"]["stats"][0]
        pe = sel["precisionEstimate"] or {}
        stds = sel["standardizations"]
        std_txt = (
            f"{stds[0]['primaryStandard']} -> {stds[0]['meanMmolL']:.4f} mmol/L (RSD {stds[0]['rsdPct']:.3f}%)"
            if stds
            else "N/A (外标校准)"
        )
        print(f"\n=== {res['title']} ===")
        print(f"  选中主方案: {sel['name']} ({sel['method']}) | SOP 基元步骤数: {sel['sopStepCount']}")
        print(f"  标定结果: {std_txt}")
        print(
            f"  正式 5 平行模拟: 均值={bs['mean']:.4g} {bs['unit']} | 偏差={bs.get('bias', 0):.3f}% | RSD={bs.get('rsd', 0):.3f}% | 回收率={bs.get('recovery', 'N/A')}%"
        )
        print(
            f"  L4 Monte-Carlo 精度预算 (k=2): U=±{pe.get('expandedUncertaintyPct')}% | 预计偏差={pe.get('predictedBiasPct')}% | 预计RSD={pe.get('predictedRsdPct')}% | 瓶颈={pe.get('dominantSourceZh')}"
        )
        for m in res["verifiedMethods"]:
            mpe = m.get("precisionEstimate") or {}
            print(
                f"    - [{m['statusZh']}] {m['name']} ({m['method']}): 验证最大偏差={m.get('maxErrorPct')}%, RSD={m.get('rsdPct')}%, U(k=2)=±{mpe.get('expandedUncertaintyPct')}%, 耗时={m.get('minutes')} min"
            )
        rr = res["reuseRecommendation"]
        print(
            f"  新样品复用推荐: {rr.get('name')} | 理由: {rr.get('reasonZh')} | 差异预警: {rr.get('differenceWarnings')}"
        )


if __name__ == "__main__":
    main()
