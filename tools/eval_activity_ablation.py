"""Reproducible quantitative ablation for ChemPilot 0.9+ simulation accuracy.

Compares:
  1. Aqueous ionic activity models: Ideal, Extended Debye-Hueckel, Davies, IUPAC-NEA SIT, Pitzer
     across I = 0.01, 0.1, 0.5, 1.0, 2.0 mol/L at 25 C.
  2. Titration endpoint estimators: Fixed-Step Crossing vs Adaptive Local-Balance vs Gran (1952)
     linearization on strong-acid and Ca-EDTA titration curves.

Writes paper-ready Markdown and CSV tables to the output directory.
"""

from __future__ import annotations

import argparse
import csv
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "lab"))

import activity
from endpoint import gran_endpoint, local_balance
from protocol import checked
from titration import acid_ph, titrate


def run_ablation(out_dir: Path):
    out_dir.mkdir(parents=True, exist_ok=True)
    ionic_strengths = (0.01, 0.1, 0.5, 1.0, 2.0)
    act_rows = []
    for i_val in ionic_strengths:
        abl = activity.activity_ablation({"ionicStrength": i_val, "tempC": 25.0})
        for row in abl["models"]:
            act_rows.append(
                dict(
                    ionicStrength=i_val,
                    model=row["model"],
                    labelZh=row["labelZh"],
                    gammaH=row["gammaH"],
                    gammaCa=row["gammaCa"],
                    pKwEff=row["pKwEff"],
                    eqPh=row["eqPh"],
                    deltaPhVsIdeal=row["deltaPhVsIdeal"],
                    log10KCaPh10=row["log10KCaPh10"],
                    applicable=row["applicable"],
                )
            )

    # Endpoint estimator ablation
    # 1. Strong acid-base (50 mmol/L HCl, 20 mL vs 100 mmol/L NaOH -> true Ve = 10.000 mL)
    v_true_acid = 10.0
    acid_trace = [(round(v * 0.2, 3), acid_ph(50.0, 20.0, 100.0, v * 0.2)) for v in range(1, 80)]
    # Crossing at pH 7.0
    acid_cross = None
    for (v1, p1), (v2, p2) in zip(acid_trace, acid_trace[1:], strict=False):
        if p1 < 7.0 <= p2:
            acid_cross = v1 + (v2 - v1) * (7.0 - p1) / (p2 - p1)
            break
    acid_gran = gran_endpoint(acid_trace, v0=20.0, kw_eff=1e-14)

    # 2. Acid-base under high-salt SIT (I=1.5 M): crossing at fixed pH 7.0 vs Gran linearization
    kw_sit = activity.effective_kw(1.5, "sit", 25.0)
    acid_sit_trace = [
        (round(v * 0.2, 3), acid_ph(50.0, 20.0, 100.0, v * 0.2, ionic_strength=1.5, activity_model="sit"))
        for v in range(1, 80)
    ]
    sit_cross = None
    for (v1, p1), (v2, p2) in zip(acid_sit_trace, acid_sit_trace[1:], strict=False):
        if p1 < 7.0 <= p2:
            sit_cross = v1 + (v2 - v1) * (7.0 - p1) / (p2 - p1)
            break
    sit_gran = gran_endpoint(acid_sit_trace, v0=20.0, kw_eff=kw_sit)

    # 3. Ca-EDTA complexometric titration: Fixed-Step Crossing vs Adaptive Local-Balance
    c_fixed = checked({"profile": "hardness", "controller": "fixed", "estimator": "crossing", "step": 0.1, "scenario": "precision"})
    c_adapt = checked({"profile": "hardness", "controller": "adaptive", "estimator": "balance", "step": 0.1, "scenario": "precision"})
    # True net volume for total hardness (48.1 mg/L Ca + 12.2 mg/L Mg, 25 mL aliquot, 10 mmol/L EDTA)
    molar_tot = 48.1 / 40.078 + 12.2 / 24.305
    v_true_edta = molar_tot * 25.0 / 10.0
    r_fixed = titrate(c_fixed, "forecast", 0, "total", "sample", molar_tot, (48.1 / 40.078) / molar_tot, 10.0)
    r_adapt = titrate(c_adapt, "forecast", 0, "total", "sample", molar_tot, (48.1 / 40.078) / molar_tot, 10.0)

    ep_rows = [
        dict(
            system="强酸碱滴定 (Ideal, 0.2 mL 步长)",
            estimator="固定步长 pH 7.0 穿越插值",
            trueMl=round(v_true_acid, 4),
            estMl=round(acid_cross, 4),
            errorMl=round(acid_cross - v_true_acid, 4),
            errorPct=round((acid_cross / v_true_acid - 1.0) * 100.0, 4),
        ),
        dict(
            system="强酸碱滴定 (Ideal, 0.2 mL 步长)",
            estimator="Gran (1952) 双侧线性化",
            trueMl=round(v_true_acid, 4),
            estMl=round(acid_gran["estimate"], 4),
            errorMl=round(acid_gran["estimate"] - v_true_acid, 4),
            errorPct=round((acid_gran["estimate"] / v_true_acid - 1.0) * 100.0, 4),
        ),
        dict(
            system="强酸碱滴定 (SIT 高盐 I=1.5 M, 0.2 mL 步长)",
            estimator="固定步长 pH 7.0 穿越插值",
            trueMl=round(v_true_acid, 4),
            estMl=round(sit_cross, 4),
            errorMl=round(sit_cross - v_true_acid, 4),
            errorPct=round((sit_cross / v_true_acid - 1.0) * 100.0, 4),
        ),
        dict(
            system="强酸碱滴定 (SIT 高盐 I=1.5 M, 0.2 mL 步长)",
            estimator="Gran (1952) 双侧线性化",
            trueMl=round(v_true_acid, 4),
            estMl=round(sit_gran["estimate"], 4),
            errorMl=round(sit_gran["estimate"] - v_true_acid, 4),
            errorPct=round((sit_gran["estimate"] / v_true_acid - 1.0) * 100.0, 4),
        ),
        dict(
            system="Ca/Mg-EDTA 络合滴定 (Precision 噪声)",
            estimator="固定步长 pM 穿越插值",
            trueMl=round(v_true_edta, 4),
            estMl=round(r_fixed["net"], 4),
            errorMl=round(r_fixed["net"] - v_true_edta, 4),
            errorPct=round((r_fixed["net"] / v_true_edta - 1.0) * 100.0, 4),
        ),
        dict(
            system="Ca/Mg-EDTA 络合滴定 (Precision 噪声)",
            estimator="自适应控步 + 局部物料平衡",
            trueMl=round(v_true_edta, 4),
            estMl=round(r_adapt["net"], 4),
            errorMl=round(r_adapt["net"] - v_true_edta, 4),
            errorPct=round((r_adapt["net"] / v_true_edta - 1.0) * 100.0, 4),
        ),
    ]

    csv_path = out_dir / "activity_ablation.csv"
    with csv_path.open("w", encoding="utf-8-sig", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(act_rows[0].keys()))
        writer.writeheader()
        writer.writerows(act_rows)

    md_lines = [
        "# ChemPilot 0.9+ 定量消融报告：溶液离子活度模型与滴定终点估计器",
        "",
        "> 来源标识：`SIMULATED`（由 `tools/eval_activity_ablation.py` 确定性生成，25 ℃）。",
        "",
        "## 1. 五类溶液活度模型跨离子强度消融（I = 0.01–2.0 mol/L）",
        "",
        "| I (mol/L) | 模型 | γ(H⁺) | γ(Ca²⁺) | pKw' | 等当点 pH | ΔpH vs Ideal | log₁₀K'(Ca-EDTA, pH 10) | 理论适用 |",
        "|---:|---|---:|---:|---:|---:|---:|---:|:---:|",
    ]
    for r in act_rows:
        md_lines.append(
            f"| {r['ionicStrength']:g} | {r['model']} | {r['gammaH']:.4f} | {r['gammaCa']:.4f} | "
            f"{r['pKwEff']:.4f} | {r['eqPh']:.4f} | {r['deltaPhVsIdeal']:+.4f} | "
            f"{r['log10KCaPh10']:.4f} | {'✓' if r['applicable'] else '超限'} |"
        )

    md_lines.extend(
        [
            "",
            "## 2. 滴定终点估计器精度对比（固定穿越 vs 自适应局部平衡 vs Gran 线性化）",
            "",
            "| 滴定体系 | 终点估计器 | 理论等当点 (mL) | 估计终点 (mL) | 体积误差 (mL) | 相对误差 (%) |",
            "|---|---|---:|---:|---:|---:|",
        ]
    )
    for r in ep_rows:
        md_lines.append(
            f"| {r['system']} | {r['estimator']} | {r['trueMl']:.4f} | {r['estMl']:.4f} | "
            f"{r['errorMl']:+.4f} | {r['errorPct']:+.4f}% |"
        )

    md_path = out_dir / "activity_ablation.md"
    md_path.write_text("\n".join(md_lines) + "\n", encoding="utf-8")
    return md_path, csv_path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--out",
        type=Path,
        default=ROOT / "research" / "runs" / "2026-12-22-PaperEval08",
    )
    ns = parser.parse_args()
    md_path, csv_path = run_ablation(ns.out)
    print(f"WROTE {md_path} and {csv_path}")


if __name__ == "__main__":
    main()
