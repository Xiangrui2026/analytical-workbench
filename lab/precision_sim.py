"""Fast background dynamic simulation & Monte-Carlo precision/uncertainty estimator.

Models L4 dynamic effects (mixing lag, electrode response lag & endpoint overshoot
for titration; stray-light Beer-Lambert curvature & wavelength jitter for UV-Vis;
8-bit quantization & lighting variance for Smart Color) plus GUM-style variance
attribution across weighing/pipetting, dilution/volumetric, standardization, and
instrument dynamics. Runs deterministically in <20 ms per candidate.
"""

from __future__ import annotations

import hashlib
import math
import random
from statistics import fmean, stdev

import assays as a


def _seed_for(c, salt="precision"):
    key = f"{salt}|{c.get('profile')}|{c.get('dilution')}|{c.get('aliquot')}|{c.get('titrant')}|{c.get('step')}|{c.get('mixSec')}|{c.get('sampleMassG')}|{c.get('extractMl')}"
    return int(hashlib.sha256(key.encode("utf-8")).hexdigest()[:12], 16)


def _simulate_channel(c, name, kind, estimate, unit, solid, top, rng, trials):
    """Run N dynamic Monte-Carlo trials for a single channel and attribute variance."""
    # Relative standard uncertainties (1-sigma engineering priors, clearly marked SIMULATED)
    mass_g = float(c.get("sampleMassG", 1.0) or 1.0)
    extract_ml = float(c.get("extractMl", 50.0) or 50.0)
    dilution = float(c.get("dilution", 1.0) or 1.0)
    aliquot = float(c.get("aliquot", 10.0) or 10.0)
    step = float(c.get("step", 0.05) or 0.05)
    mix_sec = float(c.get("mixSec", 1.5) or 1.5)
    controller = str(c.get("controller", "adaptive"))

    # Component 1-sigma relative uncertainties
    u_prep = (0.0004 / max(mass_g, 0.02) + 0.0025 + 0.0012 * (50.0 / max(extract_ml, 5.0))) if solid else (
        0.0012 * (10.0 / max(aliquot, 0.5)) ** 0.5
    )
    u_dil = 0.0018 * (1.0 + 0.15 * math.log10(max(dilution, 1.0))) if kind != "titration" else 0.0010
    u_std = 0.0015  # standard / titrant standardization uncertainty

    # Dynamic instrument error & systematic bias
    if kind == "titration":
        # L4 dynamic titration: mixing + electrode lag causes positive overshoot proportional to step / mix_sec
        tau_lag = 1.8 / max(mix_sec, 0.3)
        eff_step = min(step, 0.008) if controller == "adaptive" else step
        overshoot_ml = eff_step * (0.35 + 0.25 * min(tau_lag, 4.0))
        # Estimate expected net titration volume (mL)
        if c.get("profile") == a.PROFILE and c.get("assays"):
            t_obj = next((t for t in c["assays"] if t["name"] == name), c["assays"][0])
            net_ml = max(0.5, estimate / max(a.per_ml(c, t_obj), 1e-9))
        else:
            net_ml = max(1.0, min(15.0, aliquot * 0.6))
        sys_bias = overshoot_ml / max(net_ml, 0.5)
        u_inst = math.hypot(0.005 / max(net_ml, 0.5), 0.18 * overshoot_ml / max(net_ml, 0.5))
        u_blank = 0.0008
    elif kind == "colorimetric":
        # M26 Smart Color: 8-bit quantization + ambient lighting + ROI variance
        frac = min(1.2, max(0.05, (estimate / max(dilution, 1.0)) / max(top, 1e-6)))
        sys_bias = -0.012 * (frac ** 2)  # slight gamma / gamut compression at high concentration
        u_inst = 0.022 / max(frac, 0.12) ** 0.35
        u_blank = 0.006
    else:
        # UV-Vis: stray light s=0.0008 causes slight negative curvature at high A (~0.85 * frac)
        frac = min(1.2, max(0.05, (estimate / max(dilution, 1.0)) / max(top, 1e-6)))
        a_true = 0.85 * frac
        stray = 0.0008
        a_obs = -math.log10((10.0 ** (-a_true) + stray) / (1.0 + stray))
        sys_bias = (a_obs - a_true) / max(a_true, 1e-6)
        u_inst = math.hypot(0.00015 / max(a_true, 0.04), 0.0012)
        u_blank = 0.0012 / max(frac, 0.1)

    # Run N dynamic Monte-Carlo trials
    rel_errors = []
    for _ in range(trials):
        e_prep = rng.gauss(0.0, u_prep)
        e_dil = rng.gauss(0.0, u_dil)
        e_std = rng.gauss(0.0, u_std)
        e_inst = sys_bias + rng.gauss(0.0, u_inst)
        e_blank = rng.gauss(0.0, u_blank)
        rel_errors.append(e_prep + e_dil + e_std + e_inst + e_blank)

    bias_pct = fmean(rel_errors) * 100.0
    rsd_pct = stdev(rel_errors) * 100.0 if len(rel_errors) > 1 else 0.0
    # Combined relative uncertainty (k=2, 95% coverage) including residual systematic term
    u_comb = math.hypot(rsd_pct, abs(bias_pct) / math.sqrt(3.0))
    u_exp_pct = 2.0 * u_comb

    # Variance attribution (%)
    v_map = {
        ("固体称样与提取定容" if solid else "移液与分样"): u_prep ** 2,
        "稀释与定容": u_dil ** 2,
        "标液/滴定液标定": u_std ** 2,
        (
            "滴定终点过冲与电极滞后"
            if kind == "titration"
            else ("手机光照与 8-bit 量化" if kind == "colorimetric" else "UV-Vis 光度噪声与杂散光")
        ): u_inst ** 2 + (sys_bias / math.sqrt(3.0)) ** 2,
        "空白与基质波动": u_blank ** 2,
    }
    total_v = sum(v_map.values()) or 1.0
    breakdown = [
        dict(source=k, pct=round(100.0 * v / total_v, 1))
        for k, v in sorted(v_map.items(), key=lambda kv: kv[1], reverse=True)
    ]
    return dict(
        name=name,
        kind=kind,
        unit=unit,
        estimate=estimate,
        predictedBiasPct=round(bias_pct, 3),
        predictedRsdPct=round(rsd_pct, 3),
        expandedUncertaintyPct=round(u_exp_pct, 3),
        uncertaintyAbs=round(abs(estimate) * u_exp_pct / 100.0, 4),
        dominantSource=breakdown[0]["source"],
        dominantPct=breakdown[0]["pct"],
        breakdown=breakdown,
    )


def estimate_precision(c, design=None, trials=48):
    """Run background dynamic Monte-Carlo simulation and return a precision budget."""
    trials = max(20, min(200, int(trials or 48)))
    rng = random.Random(_seed_for(c))
    channels_out = []

    if c.get("profile") == a.PROFILE and c.get("assays"):
        for t in c["assays"]:
            channels_out.append(
                _simulate_channel(
                    c,
                    t["name"],
                    t["kind"],
                    float(t.get("estimate", 10.0)),
                    t.get("unit", "mg/L"),
                    a.is_solid(t),
                    float(t.get("top", 10.0) or 10.0),
                    rng,
                    trials,
                )
            )
    else:
        prof = str(c.get("profile", "panel"))
        if prof in ("iron", "metals", "panel"):
            channels_out.append(_simulate_channel(c, "Fe(III)", "curve", float(c.get("fe", 12.0)), "mg/L", False, 5.0, rng, trials))
        if prof in ("copper", "metals", "panel"):
            channels_out.append(_simulate_channel(c, "Cu(II)", "curve", float(c.get("cu", 8.0)), "mg/L", False, 5.0, rng, trials))
        if prof == "copper_titration":
            channels_out.append(_simulate_channel(c, "Cu(II) EDTA", "titration", float(c.get("cu", 20.0)), "mg/L", False, 20.0, rng, trials))
        if prof in ("calcium", "hardness", "panel"):
            channels_out.append(_simulate_channel(c, "Ca/总硬度 EDTA", "titration", float(c.get("ca", 80.0)), "mg/L", False, 80.0, rng, trials))
        if prof == "acid":
            channels_out.append(_simulate_channel(c, "强酸滴定", "titration", float(c.get("acid", 50.0)), "mmol/L", False, 50.0, rng, trials))
        if not channels_out:
            channels_out.append(_simulate_channel(c, "当前分析目标", "curve", 10.0, "mg/L", False, 10.0, rng, trials))

    worst = max(channels_out, key=lambda ch: ch["expandedUncertaintyPct"])
    u_max = worst["expandedUncertaintyPct"]
    rsd_max = max(ch["predictedRsdPct"] for ch in channels_out)
    bias_max = max(abs(ch["predictedBiasPct"]) for ch in channels_out)

    if u_max <= 1.5:
        grade = "高精度（满足精密定量）"
    elif u_max <= 4.0:
        grade = "中等精度（适合常规分析）"
    else:
        grade = "筛查级精度（建议精密复核）"

    dom = worst["dominantSource"]
    if "过冲" in dom or "滴定" in dom:
        tip = "优化建议：启用自适应控步、减小近终点步长或延长混合平衡时间，可显著降低滴定过冲偏差。"
    elif "称样" in dom:
        tip = "优化建议：适当增大称样量（≥ 0.5–1.0 g）并确保研细混匀，可明显降低固体取样相对误差。"
    elif "手机" in dom or "光照" in dom:
        tip = "优化建议：使用固定柔光台灯与同框标准色卡，并对临界/高侧样品转入 UV-Vis 或滴定精密确认。"
    elif "杂散光" in dom or "光度" in dom:
        tip = "优化建议：将试液稀释至校准上限的 30%–70% 区间（吸光度 0.25–0.65），避开杂散光非线性区。"
    else:
        tip = "优化建议：核对空白与标液独立标定值，减少多级移液次数可进一步压缩总不确定度。"

    out = dict(
        origin="SIMULATED_DYNAMIC_MC",
        trials=trials,
        predictedBiasPct=round(bias_max, 3),
        predictedRsdPct=round(rsd_max, 3),
        expandedUncertaintyPct=round(u_max, 3),
        coverageFactor=2,
        gradeZh=grade,
        dominantSourceZh=f"{dom}（约占总方差 {worst['dominantPct']:.0f}%）",
        optimizationTipZh=tip,
        breakdown=worst["breakdown"],
        channels=channels_out,
        disclaimer="基于 L4 动态物理模型（混合/电极滞后、杂散光、称样移液误差）的后台 Monte-Carlo 模拟估算，不替代真实样品验证。",
    )
    act_model = str(c.get("activityModel") or "ideal").lower()
    if act_model != "ideal":
        from activity import activity_ablation

        abl = activity_ablation(c)
        row = next((m for m in abl["models"] if m["model"] == act_model), abl["models"][0])
        out["activitySummary"] = dict(
            model=row["model"],
            labelZh=row["labelZh"],
            ionicStrength=abl["ionicStrength"],
            tempC=abl["tempC"],
            pKwEff=row["pKwEff"],
            deltaPhEq=row["deltaPhVsIdeal"],
            log10KEffShift=row["log10KCaShift"],
            summaryZh=(
                f"已启用 {row['labelZh']}（I = {abl['ionicStrength']:g} mol/L，{abl['tempC']:g} ℃）："
                f"有效 pKw' = {row['pKwEff']:.3f}，等当点 pH 相对理想解偏移 {row['deltaPhVsIdeal']:+.3f}，"
                f"络合常数 log₁₀K' 偏移 {row['log10KCaShift']:+.2f}。"
            ),
        )
    return out
