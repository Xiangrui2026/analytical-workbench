"""Titrant standardization sub-architecture: primary standards, atomic SOPs, auto & manual replay."""

from __future__ import annotations

import math
import random
import re
import statistics as st

PRIMARY_STANDARDS = {
    "naoh": dict(
        id="khp",
        primaryStandard="邻苯二甲酸氢钾 (KHP)",
        formula="KHC₈H₄O₄",
        molarMass=204.22,
        ratio=1.0,
        drying="105–110 ℃ 烘箱干燥 2 h 后置于干燥器冷却至室温",
        dissolve="加入约 50 mL 新煮沸冷却的去离子水充分溶解",
        indicator="酚酞指示液（2–3 滴）",
        endpoint="无色变为微粉红色且保持 30 s 不褪色（pH ≈ 8.7）",
    ),
    "hcl": dict(
        id="na2co3",
        primaryStandard="无水碳酸钠 (Na₂CO₃)",
        formula="Na₂CO₃",
        molarMass=105.99,
        ratio=2.0,
        drying="270–300 ℃ 灼烧至恒重后置于干燥器冷却至室温",
        dissolve="加入约 50 mL 去离子水充分溶解",
        indicator="溴甲酚绿-甲基红混合指示液（或甲基橙）",
        endpoint="溶液由绿色变为暗红色，煮沸 2 min 赶除 CO₂ 冷却后微滴至暗红色",
    ),
    "edta": dict(
        id="caco3",
        primaryStandard="基准碳酸钙 (CaCO₃)",
        formula="CaCO₃",
        molarMass=100.09,
        ratio=1.0,
        drying="110 ℃ 干燥 2 h 后置于干燥器冷却至室温",
        dissolve="用少量水润湿后滴加稀盐酸助溶，加 10 mL pH 10 氨-氯化铵缓冲液（或 pH 12 碱液）",
        indicator="铬黑 T 或钙指示剂",
        endpoint="溶液由紫红色变为纯蓝色且 30 s 不返色",
    ),
    "iodine": dict(
        id="k2cr2o7",
        primaryStandard="基准重铬酸钾 (K₂Cr₂O₇)",
        formula="K₂Cr₂O₇",
        molarMass=294.18,
        ratio=6.0,
        drying="120 ℃ 干燥 2 h 后置于干燥器冷却至室温",
        dissolve="溶于 25 mL 水，加入过量 KI 与稀酸避光静置 5 min 析出定量 I₂",
        indicator="淀粉指示液（滴定至淡黄色时加入 2 mL）",
        endpoint="蓝色恰好褪去呈亮绿色且 30 s 不返蓝",
    ),
    "kmno4": dict(
        id="na2c2o4",
        primaryStandard="基准草酸钠 (Na₂C₂O₄)",
        formula="Na₂C₂O₄",
        molarMass=134.00,
        ratio=0.4,
        drying="105–110 ℃ 干燥 2 h 后置于干燥器冷却至室温",
        dissolve="加入约 50 mL 水与 10 mL 稀硫酸，加热至 75–85 ℃",
        indicator="自身指示剂（无需外加指示剂）",
        endpoint="溶液呈微粉红色且保持 30 s 不褪色",
    ),
    "agno3": dict(
        id="nacl",
        primaryStandard="基准氯化钠 (NaCl)",
        formula="NaCl",
        molarMass=58.44,
        ratio=1.0,
        drying="500–600 ℃ 灼烧至恒重（或 270 ℃ 干燥）后冷却至室温",
        dissolve="溶于 50 mL 中性去离子水（pH 6.5–10.5）",
        indicator="5% 铬酸钾（K₂CrO₄）指示液 1 mL",
        endpoint="出现淡砖红色 Ag₂CrO₄ 沉淀且充分摇动不消失",
    ),
    "generic": dict(
        id="custom_std",
        primaryStandard="对应基准物质（按方法指定）",
        formula="基准物",
        molarMass=100.0,
        ratio=1.0,
        drying="按国标规定温度干燥恒重后置于干燥器冷却至室温",
        dissolve="用去离子水或规定介质在 250 mL 锥形瓶中完全溶解",
        indicator="方法指定指示剂或复合电极",
        endpoint="颜色突跃或电位突跃稳定保持 30 s",
    ),
}


def is_titrant_row(row):
    if not isinstance(row, dict):
        return False
    return row.get("unit") == "mmol/L" and (
        row.get("key") in ("naoh", "edta") or row.get("sku") in ("naoh", "edta")
    )


def _match_standard(c, row):
    custom = None
    label = f"{row.get('label', '')} {row.get('key', '')} {row.get('sku', '')}"
    if c.get("profile") == "composed":
        for t in c.get("assays", []):
            if t.get("kind") == "titration":
                label += f" {t.get('titrantName', '')} {t.get('titrationType', '')} {t.get('name', '')}"
                if t.get("primaryStandard") and custom is None:
                    custom = t
    low = label.lower()
    if re.search(r"kmno4|高锰酸钾|permanganate", low):
        base = PRIMARY_STANDARDS["kmno4"]
    elif re.search(r"agno3|硝酸银|银量|precipitation|沉淀", low):
        base = PRIMARY_STANDARDS["agno3"]
    elif re.search(r"i2|i₂|碘|na2s2o3|硫代硫酸钠|iodometr|redox|氧化还原|斐林", low):
        base = PRIMARY_STANDARDS["iodine"]
    elif re.search(r"edta|络合|complexometr|钙|镁|硬度", low):
        base = PRIMARY_STANDARDS["edta"]
    elif re.search(r"\bhcl\b|盐酸|硫酸|h2so4", low) and "naoh" not in low:
        base = PRIMARY_STANDARDS["hcl"]
    elif re.search(r"naoh|氢氧化钠|koh|碱|acid_base|酸", low):
        base = PRIMARY_STANDARDS["naoh"]
    else:
        base = PRIMARY_STANDARDS["generic"]
    if custom:
        merged = dict(base)
        merged["primaryStandard"] = custom["primaryStandard"]
        if custom.get("standardMolarMass"):
            merged["molarMass"] = float(custom["standardMolarMass"])
        if custom.get("standardRatio"):
            merged["ratio"] = float(custom["standardRatio"])
        if custom.get("standardIndicator"):
            merged["indicator"] = custom["standardIndicator"]
        if custom.get("standardEndpoint"):
            merged["endpoint"] = custom["standardEndpoint"]
        return merged
    return base


def standardization_spec(c, row):
    """Build primary-standard specification & atomic SOP steps for a titrant row."""
    if not is_titrant_row(row):
        return None
    std = _match_standard(c, row)
    target = float(row["target"])
    expected_ml = 20.0
    # C(mmol/L) = m(mg) * ratio * 1000 / (M * V(mL))  =>  m(mg) = C * V * M / (ratio * 1000)
    rec_mass = round(target * expected_ml * std["molarMass"] / (std["ratio"] * 1000.0), 2)
    name = row.get("label") or row["key"]
    sop_steps = [
        dict(
            step=1,
            title=f"基准物干燥与 3 份平行精确称量（{std['primaryStandard']}）",
            glassware="万分之一电子天平、称量瓶/称量纸、药匙、250 mL 锥形瓶 × 3",
            action=(
                f"① 确认基准物「{std['primaryStandard']}」已按要求预处理（{std['drying']}）。"
                f"② 分别用减量法或去皮法向 3 个编号为标定 1、2、3 的 250 mL 锥形瓶中精确称入约 {rec_mass:g} mg 基准物（允许 ±10%，精确至 0.1 mg）。"
            ),
            tip="不必强求称到整数，关键是如实记录每份实际毫克数（mg），使单次标定消耗滴定液落在 15–22 mL 最佳精度区。",
            check=f"3 份基准物均已称入对应锥形瓶，实际质量（约 {rec_mass:g} mg）已如实记录。",
            fillGuide="【填入下方《滴定液标定》】平行 1–3 的「基准物质量 (mg)」列",
        ),
        dict(
            step=2,
            title="溶解基准物与加入指示剂/介质",
            glassware="250 mL 锥形瓶 × 3、洗瓶、指示剂滴瓶",
            action=f"① 向各锥形瓶中按规程溶解：{std['dissolve']}。② 摇匀至完全溶解无颗粒后，加入{std['indicator']}。",
            tip="溶解时轻摇锥形瓶使瓶壁粘附的微量固体全部冲入液面以下。",
            check="3 份基准溶液澄清透明、指示剂已加入。",
            fillGuide="无需填表，准备就绪后立即进入下一步标定滴定",
        ),
        dict(
            step=3,
            title=f"滴定管润洗排泡与 3 次平行标定滴定（{name}）",
            glassware="25 mL 滴定管、铁架台与滴定管夹、白瓷板/白纸",
            action=(
                f"① 用待标定的 {name}（名义 {target:g} mmol/L）润洗 25 mL 滴定管 3 遍，装液并彻底排出尖嘴气泡，记下初读数 V_初。"
                f"② 逐份滴定标定 1、2、3 锥形瓶（预计消耗约 {expected_ml:g} mL），近终点时改用半滴操作并冲洗内壁。"
                f"③ 达到终点「{std['endpoint']}」立即停止，静置 30 s 读出 V_终，计算净耗体积 V = V_终 − V_初（mL）。"
            ),
            tip="同批做 1 份空白试验（不加基准物）以核查指示剂空白消耗，必要时扣除。",
            check="3 份平行标定净耗体积均已精确读至 0.01 mL。",
            fillGuide="【填入下方《滴定液标定》】平行 1–3 的「净耗体积 (mL)」列",
        ),
        dict(
            step=4,
            title="计算标定浓度 C 与精密度 RSD 并回填",
            glassware="记录表 / ChemPilot 标定面板",
            action=(
                f"① 按公式 C(mmol/L) = m(mg) × {std['ratio']:g} × 1000 ÷ ({std['molarMass']:g} × V(mL)) 分别计算 3 次平行浓度。"
                f"② 核查 3 次平行 RSD ≤ 0.3% 且相对名义浓度偏差 ≤ ±5%，合格后将均值回填至配液表「标定使用值」。"
            ),
            tip="若某份读数明显异常或 RSD > 0.3%，不得人为凑数，须补做平行标定。",
            check="标定均值与 RSD 均满足要求，已回填至配液记录。",
            fillGuide="【点击下方「计算标定浓度并回填」】核对均值与 RSD 后，再填写《实际配制记录》点击下一步",
        ),
    ]
    return dict(
        key=row["key"],
        sku=row.get("sku", row["key"]),
        name=name,
        needsStandardization=True,
        targetMmolL=target,
        primaryStandard=std["primaryStandard"],
        formula=std["formula"],
        molarMass=std["molarMass"],
        ratio=std["ratio"],
        recommendedMassMg=rec_mass,
        expectedVolumeMl=expected_ml,
        indicator=std["indicator"],
        endpoint=std["endpoint"],
        formulaText=f"C(mmol/L) = m(mg) × {std['ratio']:g} × 1000 / ({std['molarMass']:g} × V(mL))",
        sopSteps=sop_steps,
    )


def specs_for_rows(c, rows):
    out = []
    for r in rows or []:
        spec = standardization_spec(c, r)
        if spec:
            out.append(spec)
    return out


def run_standardization(c, row, mode="auto", manual_replicates=None, stage="pre", true_mmol_l=None):
    """Execute auto simulated standardization or calculate manual 3-replicate standardization."""
    spec = standardization_spec(c, row)
    if not spec:
        raise ValueError(f"{row.get('label', row.get('key', ''))} 不是需要标定的滴定液。")
    if mode not in ("auto", "manual"):
        raise ValueError("标定方式仅支持 auto（自动机器标定）或 manual（手动滴定标定）。")
    molar_mass = spec["molarMass"]
    ratio = spec["ratio"]
    target = spec["targetMmolL"]
    replicates = []

    if mode == "auto":
        scale = {"ideal": 0, "precision": 1, "stress": 5}.get(c.get("scenario", "precision"), 1)
        rng = random.Random(f"CP2/{c.get('seed', 1)}/{stage}/std/{spec['key']}")
        actual_c = float(true_mmol_l) if true_mmol_l is not None else target * (1 + rng.gauss(0, 0.0004 * scale))
        for idx in range(1, 4):
            mass_mg = round(spec["recommendedMassMg"] * (1 + rng.gauss(0, 0.0003 * scale)), 3)
            true_v = mass_mg * ratio * 1000.0 / (molar_mass * actual_c)
            vol_ml = round(true_v + rng.gauss(0, 0.006 * scale), 4)
            if vol_ml <= 0:
                raise ValueError("自动标定模拟体积无效。")
            calc_c = mass_mg * ratio * 1000.0 / (molar_mass * vol_ml)
            replicates.append(
                dict(
                    index=idx,
                    massMg=mass_mg,
                    volumeMl=vol_ml,
                    mmolL=round(calc_c, 6),
                    origin="SIMULATED",
                )
            )
        origin = "SIMULATED"
    else:
        if not isinstance(manual_replicates, list) or len(manual_replicates) < 3:
            raise ValueError("手动标定至少需要填写 3 次平行实验的基准物质量（mg）与滴定净耗体积（mL）。")
        for idx, item in enumerate(manual_replicates, 1):
            if not isinstance(item, dict):
                raise ValueError(f"第 {idx} 次标定记录格式无效。")
            try:
                mass_mg = float(item["massMg"])
                vol_ml = float(item["volumeMl"])
            except (KeyError, TypeError, ValueError):
                raise ValueError(f"第 {idx} 次标定缺少基准物质量（mg）或滴定净耗体积（mL），请如实填写。") from None
            if not (math.isfinite(mass_mg) and math.isfinite(vol_ml) and 0 < mass_mg <= 1e6 and 0 < vol_ml <= 500):
                raise ValueError(f"第 {idx} 次标定的质量或体积超出合理范围。")
            calc_c = mass_mg * ratio * 1000.0 / (molar_mass * vol_ml)
            replicates.append(
                dict(
                    index=idx,
                    massMg=round(mass_mg, 4),
                    volumeMl=round(vol_ml, 4),
                    mmolL=round(calc_c, 6),
                    origin="MANUAL_UNVERIFIED",
                )
            )
        origin = "MANUAL_UNVERIFIED"

    vals = [r["mmolL"] for r in replicates]
    mean_c = st.fmean(vals)
    sd = st.stdev(vals) if len(vals) > 1 else 0.0
    rsd_pct = 100.0 * sd / abs(mean_c) if mean_c else 0.0
    dev_pct = 100.0 * (mean_c / target - 1.0) if target else 0.0
    errors = []
    if rsd_pct > 0.3:
        errors.append(f"3 次平行标定 RSD 为 {rsd_pct:.3f}%，超过 0.3% 精密度上限。")
    if abs(dev_pct) > 5.0:
        errors.append(f"标定均值相对名义浓度偏差 {dev_pct:+.2f}%，超过 ±5% 范围。")
    ok = not errors
    mode_zh = "自动机器标定（SIMULATED）" if mode == "auto" else "手动滴定标定（MANUAL_UNVERIFIED）"
    summary = (
        f"{mode_zh}：基准物 {spec['primaryStandard']}，{len(replicates)} 次平行均值 "
        f"{mean_c:.4f} mmol/L，RSD {rsd_pct:.3f}%（相对名义值偏差 {dev_pct:+.2f}%），"
        + ("标定合格。" if ok else "标定超限，请复核并重标。")
    )
    return dict(
        key=spec["key"],
        sku=spec["sku"],
        name=spec["name"],
        mode=mode,
        origin=origin,
        primaryStandard=spec["primaryStandard"],
        formula=spec["formula"],
        molarMass=molar_mass,
        ratio=ratio,
        targetMmolL=target,
        nominalMmolL=target,
        replicates=replicates,
        meanMmolL=round(mean_c, 6),
        rsdPct=round(rsd_pct, 4),
        deviationPct=round(dev_pct, 4),
        ok=ok,
        errors=errors,
        summary=summary,
    )
