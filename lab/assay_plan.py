"""Material balance and procedures shared by proposed and frozen methods."""

from __future__ import annotations

import math

import assays as a
import precision_sim
import sop_guide
from standardization import specs_for_rows

POINTS = (0, 0.10, 0.25, 0.5, 0.75, 1)
ROLES = [("sample", "样品"), ("reference", "独立核查"), ("spike", "处理前加标")]


def kit(c):
    routine = c.get("routine", False)
    n = c["n"] + (0 if routine else 6)
    phases = 2 + int(c["spike"])
    rows, demand = [], []
    water = 0

    def stock(sku, name, amount, unit="mL"):
        demand.append(dict(sku=sku, name=name, qty=round(amount, 6), unit=unit))

    def solution(k, sku, label, strength, target, final, unit):
        nonlocal water
        transfer = round(target / strength * final, 6)
        rows.append(
            dict(
                key=k,
                sku=sku,
                label=label,
                strength=strength,
                target=target,
                final=final,
                unit=unit,
                transfer=transfer,
            )
        )
        water += final - transfer
        return transfer

    tit = 0
    mix = 0
    count = 0
    color_mix = 0
    color_count = 0
    for b, t in a.targets(c).items():
        if t["kind"] == "titration":
            tit += 1
            continue
        if t["kind"] == "colorimetric":
            color_count += 1
            for i, v in enumerate(POINTS[1:], 1):
                color_mix += solution(
                    b + f"s{i}", "colorMix", f"{t['name']} · 色标 S{i}", 500, 100 * v, max(10, n * 2), "% FS"
                )
            water += n * 2  # S0 blank
            continue
        count += 1
        for i, v in enumerate(POINTS[1:], 1):
            mix += solution(
                b + f"s{i}", "curveMix", f"{t['name']} · S{i}", 500, 100 * v, max(10, n * 2), "% FS"
            )
        water += n * 2  # S0
    if tit:
        tit_names = list(
            dict.fromkeys(a.titrant_name(t) for t in c["assays"] if t["kind"] == "titration")
        )
        tit_label = " / ".join(tit_names) if tit_names else "NaOH"
        final = 50 * math.ceil(20 * phases * n * tit / 50)
        v = solution("naoh", "naoh", f"{tit_label} 工作液", 1000, c["titrant"], final, "mmol/L")
        stock("naoh", f"{tit_label} 母液 1000 mmol/L", v)
        stock("naohref", f"独立核查与加标包 · {tit_label}", n * tit * phases, "份")
    if count:
        stock("curveMix", "按通道配套的混合外标母液 · 虚拟", mix)
        stock("curveRef", "独立核查与加标标准 · 虚拟", n * count * phases, "份")
    if color_count:
        stock("colorMix", "比色标准色系母液 · 虚拟", color_mix)
        stock("colorKit", "显色剂与比色容器套件 · 虚拟", n * color_count * (phases + 6), "份")
        stock("colorRef", "比色独立核查与加标标准 · 虚拟", n * color_count * phases, "份")
    for p in a.portions(c):
        if p.get("sampleState") == "solid":
            water += n * p["extractMl"] * p["copies"]
            if p["dilution"] > 1:
                water += n * 10 * (1 - 1 / p["dilution"]) * p["copies"]
        else:
            water += n * (p["workingMl"] - p["sourceMl"]) * p["copies"]
    stock("negative", "阴性模拟基质对照", n * (count + tit + color_count), "份")
    stock("water", "稀释与提取用水", water)
    return rows, demand


def check(c):
    tests = []

    def add(name, passed, detail):
        tests.append(dict(name=name, ok=passed, detail=detail))

    for b, t in a.targets(c).items():
        if t["kind"] in ("curve", "colorimetric"):
            f = a.working_concentration(c, t, c[b]) / t["top"]
            upper = 0.85 if c["spike"] else 1
            add(
                t["name"], 0.10 <= f <= upper, f"预计占校准上限 {f * 100:.3g}%，需 10–{upper * 100:g}%。"
            )
        else:
            net = c[b] / a.per_ml(c, t)
            upper = 15.8 if c["spike"] else 18
            add(t["name"], 0.5 <= net <= upper, f"净耗 {net:.4g} mL，需 0.5–{upper:g} mL。")
    portions_list = list(a.portions(c))
    per = sum(x["perRunMl"] for x in portions_list)
    runs_total = c["n"] + (0 if c.get("routine") else 3)
    volume = per * runs_total
    vol_unit = "g" if a.all_solid(c) else ("g/mL" if a.has_solid(c) else "mL")
    total_mass_g = sum(x.get("perRunG", 0.0) for x in portions_list) * runs_total
    add(
        "原样用量",
        volume <= c["sampleMl"],
        f"需 {volume:.6g} {vol_unit}，可用 {c['sampleMl']:g} {vol_unit}。",
    )
    rows, required = kit(c)
    result = dict(
        ok=all(r["ok"] for r in tests),
        constraints=tests,
        volume=volume,
        volumeUnit=vol_unit,
        rows=rows,
        required=required,
    )
    if total_mass_g > 0:
        result["totalMassG"] = round(total_mass_g, 6)
    if c.get("routine"):
        full = {q["sku"]: q["qty"] for q in kit(c | {"routine": False})[1]}
        saved = [
            r | dict(qty=round(full[r["sku"]] - r["qty"], 6))
            for r in required
            if full[r["sku"]] > r["qty"]
        ]
        result.update(
            avoided=saved,
            avoidedSampleMl=3 * per,
            sequence=f"例行测定　沿用批准方法，做 {c['n']} 次平行。保留本批标定、空白、独立核查与原始读数。",
        )
    return result


def definition(t):
    prep = "（固体称样提取）" if a.is_solid(t) else ""
    if t["kind"] == "curve":
        scope = "，分项为 " + "、".join(t["components"]) if t.get("components") else ""
        wl = f"，{t['wavelengthNm']:g} nm" if t.get("wavelengthNm") else ""
        pt = f"（{a.photometry_type_label(t)}{wl}）" if t.get("photometryType") or wl else ""
        return f"{t['name']}{prep} / {t['unit']}{pt}{scope}。"
    if t["kind"] == "colorimetric":
        extra = f"，显色体系：{t.get('reagent', '专用显色体系')}"
        if t.get("threshold") is not None:
            hw = t.get("retestHalfWidth") or round(t["threshold"] * 0.15, 6)
            extra += f"，初筛阈值 {t['threshold']:g} ± {hw:g} {t['unit']}"
        return f"{t['name']}{prep} / {t['unit']}（手机比色 M26{extra}）。"
    tt = a.titration_type_label(t)
    return f"{t['name']}{prep} / {t['unit']}（{tt}），{a.endpoint_label(t)}，每 mol {a.titrant_name(t)} 折算 {t['equivalent']:g} g。"


def _beginner_summary(c):
    names = a.names(c)
    tech = a.technique(c)
    parts = [f"本方案采用「{tech}（{a.method(c)}）」测定 {names}。"]
    if a.has_solid(c):
        parts.append(
            f"固体前处理：每份称取 {c['sampleMassG']:g} g 样品，用 {c['extractMl']:g} mL 提取液溶解定容并澄清"
            + (f"，再稀释 {c['dilution']:g} 倍测定。" if any(t["kind"] != "titration" for t in c["assays"]) else "。")
        )
    elif any(t["kind"] == "colorimetric" for t in c["assays"]):
        parts.append(
            f"手机比色流程：稀释 {c['dilution']:g} 倍后，将空白 S0、5 档标准色（S1–S5）与样品同图拍照，程序自动提取 ROI RGB 并拟合表观吸光度曲线。"
        )
    parts.append("以下参数与浓度均为模拟情景假设，正式实测前请按实际样品复核。")
    return "".join(parts)


def plan(c):
    references = {"G03", "G04"}
    notes = []
    branches = []
    readings = []
    colorimetric_spec = []
    steps = [
        "核对样品来源，混匀后独立分样。"
        + ("固体样品应充分研磨混匀，记录称量天平编号与环境温湿度。" if a.has_solid(c) else ""),
        "核查试剂、批号与量具。按配液表移取、定容、混匀并独立标定。分路做全程空白和阴性基质对照。",
    ]
    if c["spike"]:
        steps.append(
            "每路另取等量原样，在处理前加入独立标准，维持相同终体积。回收率按净增量除以加入量计算。"
        )
    for b, t in a.targets(c).items():
        name = t["name"]
        tit = t["kind"] == "titration"
        color = t["kind"] == "colorimetric"
        solid = a.is_solid(t)
        parts = t.get("components", [])
        refs = {"G03"}
        if tit:
            refs.update(("S16", "S18"))
            if "乳酸" in name:
                notes.append(
                    "S16 参考 GB 12456—2021 的空白与当量折算。分样体积按虚拟仪器另设，不作标准方法复现。S18 为修改单发布记录。"
                )
            if c["titMode"] == "manual":
                steps.append("人工滴定演练只录初读、终读、空白，阴性基质的选择性须另核。")
        if color:
            refs.update(("P14", "P21", "P22"))
            notes.append(
                f"{name} 采用 M26 手机比色（{t.get('reagent', '专用显色体系')}）。手机宽带表观吸光度不等同于 UV-Vis 单色吸光度，临界与高侧结果须转精密确认。"
            )
            colorimetric_spec.append(
                dict(
                    channel=b,
                    name=name,
                    unit=t["unit"],
                    workingUnit=a.working_unit(t),
                    top=t["top"],
                    dilution=c["dilution"],
                    reagent=t.get("reagent", "专用显色体系"),
                    colorChannel=t.get("colorChannel", "auto"),
                    threshold=t.get("threshold"),
                    retestHalfWidth=t.get("retestHalfWidth"),
                    confirmatoryMethod=t.get("confirmatoryMethod", "UV-Vis 或独立精密法确认"),
                    standards=[round(t["top"] * v, 6) for v in POINTS],
                )
            )
        if solid:
            notes.append(
                f"{name} 涉及固体称样（{c['sampleMassG']:g} g）与提取定容（{c['extractMl']:g} mL）。模拟未涵盖真实提取率与消解效率，须由实样加标或标准物质验证。"
            )
        if "游离氨基酸" in name and a.hints(c["task"], c["matrix"])["soy"]:
            refs.update(("P33", "S17"))
            notes.append(
                "P33 仅参考酱油分离与分项分析。Lin 等，Foods，2026，DOI 10.3390/foods15040706。"
            )
            notes.append("本次只计算列出的游离组分之和，不代表氨基酸态氮、水解氨基酸总量或整瓶质量。")
        references.update(refs)
        if color:
            branches.extend(
                [
                    [
                        "A",
                        name,
                        t.get("confirmatoryMethod", "UV-Vis / 独立精密法确认"),
                        "临界与高侧确认",
                        "用于复核手机比色临界区及超标样品",
                        "G03 · G04",
                    ],
                    [
                        "B",
                        name,
                        f"手机比色 M26（{t.get('reagent', '专用显色体系')}）",
                        "同图快速定量与初筛",
                        t["method"],
                        " · ".join(sorted(refs)),
                    ],
                    [
                        "C",
                        name,
                        "目视色阶初筛",
                        "超快速分档",
                        "反光、气泡、过曝或临界区立即重拍或复测",
                        "P21 · G04",
                    ],
                ]
            )
        else:
            branches.extend(
                [
                    [
                        "A",
                        name,
                        "固定终点电位滴定" if tit else "分离后独立外标" if parts else "外标工作曲线",
                        "定量与独立核查",
                        t["method"],
                        " · ".join(sorted(refs)),
                    ],
                    [
                        "B",
                        name,
                        "平行分样与加标" if c["spike"] else "平行与核查",
                        "响应及干扰复核",
                        "异常冻结，另验选择性",
                        "G03",
                    ],
                    ["C", name, "筛查设想 · 未验证", "保留作初筛", "仅提示复核，不能替代定量", "G04"],
                ]
            )
        steps.extend([definition(t), t["method"]])
        spike = c["spike"]
        if tit:
            tn = a.titrant_name(t)
            ep = a.endpoint_label(t)
            if solid:
                steps.append(
                    f"{name}　称取 {c['sampleMassG']:g} g 样品（{'每片计' if t['unit'] == 'mg/tablet' else '精称'}），溶解提取并定容至 {c['extractMl']:g} mL，澄清后移取 {c['aliquot']:g} mL 补至 {max(25, c['aliquot']):g} mL。"
                    f"按标定 {tn}（名义 {c['titrant']:g} mmol/L）滴至 {ep}，扣除同体积空白后折算为 {t['unit']}。核查量等效 8 mL 名义滴定液。"
                    + ("加标量等效 2 mL 名义滴定液。" if spike else "")
                )
            else:
                steps.append(
                    f"{name}　独立取原样 {c['aliquot']:g} mL，以纯水/介质补至 {max(25, c['aliquot']):g} mL。校核电极/指示剂，搅拌，按标定 {tn}（名义 {c['titrant']:g} mmol/L）滴至 {ep}。同体积空白。净耗 = 终读 − 初读 − 空白。"
                    f"结果（g/L）= 净耗(mL) × 标定值(mmol/L) × {t['equivalent']:g} ÷ (1000 × {c['aliquot']:g} mL)，折为 {t['unit']}。核查量等效 8 mL 名义滴定液。"
                    + ("加标量等效 2 mL 名义滴定液。" if spike else "")
                )
            for role, caption in ROLES[: 2 + int(spike)]:
                readings.append(dict(key=b + "_" + role, label=name + " · " + caption))
        elif color:
            work_u = a.working_unit(t)
            prep_prefix = (
                f"称取 {c['sampleMassG']:g} g 样品提取定容至 {c['extractMl']:g} mL，澄清后稀释 {c['dilution']:g} 倍（工作液单位 {work_u}）。"
                if solid
                else f"总稀释 {c['dilution']:g} 倍，试液终体积 10 mL。"
            )
            thr_note = ""
            if t.get("threshold") is not None:
                hw = t.get("retestHalfWidth") or round(t["threshold"] * 0.15, 6)
                thr_note = f" 初筛阈值 {t['threshold']:g} {t['unit']}，临界复测带 ±{hw:g} {t['unit']}（临界与高侧转 {t.get('confirmatoryMethod', '精密确认')}）。"
            steps.append(
                f"{name} · 手机比色（M26）　{prep_prefix}使用 {t.get('reagent', '专用显色体系')} 同批显色，"
                f"在均匀无反光照明下同图拍摄空白 S0、标准色 S1–S5（10–100% FS，上限 {t['top']:g} {work_u}）与未知样。"
                f"提取各 ROI RGB 均值并按表观吸光度 A = log₁₀(I₀/I) 线性拟合反算（回算单位 {t['unit']}）。独立核查 45% FS。"
                + ("加标 15% FS。" if spike else "")
                + thr_note
            )
            if c.get("uvMode", "auto") == "manual":
                for suffix, desc, fields in [
                    ("low", "S0 / S1 / S2（表观吸光度）", ["s0", "s1", "s2"]),
                    ("high", "S3 / S4 / S5（表观吸光度）", ["s3", "s4", "s5"]),
                    (
                        "read",
                        "样品 / 核查" + (" / 加标" if spike else ""),
                        ["sample", "reference"] + (["spike"] if spike else []),
                    ),
                    ("qc", "阴性基质 / 末空白", ["negative", "end"]),
                ]:
                    readings.append(
                        dict(key=f"{b}_0_{suffix}", label=f"{b} · {name} · {desc}", fields=fields)
                    )
        else:
            work_u = a.working_unit(t)
            spans = "、".join(f"{part} {frac * t['top']:.5g}" for part, frac in a.fractions(t).items())
            prep_prefix = (
                f"称取 {c['sampleMassG']:g} g 样品提取定容至 {c['extractMl']:g} mL，澄清后稀释 {c['dilution']:g} 倍。"
                if solid
                else f"总稀释 {c['dilution']:g} 倍，含处理试剂及定容，试液终体积 10 mL。"
            )
            steps.append(
                f"{name}　{prep_prefix}分项校准上限（{work_u}）为 {spans}。"
                "以各自上限为 100% FS。S0 空白，混标 S1–S5 分别为 10、25、50、75、100% FS。各项按独立响应 y = kx + b 拟合，逐项反算并回算原样含量，最后求和。独立核查 45% FS。"
                + ("加标 15% FS。" if spike else "")
            )
            if c.get("uvMode", "auto") == "manual":
                for j, part in enumerate(a.fractions(t)):
                    for suffix, desc, fields in [
                        ("low", "S0 / S1 / S2", ["s0", "s1", "s2"]),
                        ("high", "S3 / S4 / S5", ["s3", "s4", "s5"]),
                        (
                            "read",
                            "样品 / 核查" + (" / 加标" if spike else ""),
                            ["sample", "reference"] + (["spike"] if spike else []),
                        ),
                        ("qc", "阴性基质 / 末空白", ["negative", "end"]),
                    ]:
                        readings.append(
                            dict(key=f"{b}_{j}_{suffix}", label=f"{b} · {part} · {desc}", fields=fields)
                        )
    seq = len(steps)
    steps.extend(
        [
            f"试验顺序　预实验 3 次，独立 3 水平验证，批准后正式测定 {c['n']} 次。参考样另备。",
            f"核查及回收偏差 ≤ {c['tolerance']:g}%，平行 RSD ≤ {c['maxRsd']:g}%，校准 R² ≥ {c['minR2']:g}。超范围或质控失控则暂停。"
            "记录单位、母液与处理批次，保留原始读数及复算依据。",
        ]
    )
    has_tit = any(t["kind"] == "titration" for t in c["assays"])
    has_uv = any(t["kind"] == "curve" for t in c["assays"])
    has_color = bool(colorimetric_spec)
    chk = check(c)
    out = chk | dict(
        routes=branches,
        refs=sorted(references),
        notes=notes,
        sop=steps,
        sequenceIndex=seq,
        manual=readings,
        hasColorimetric=has_color,
        colorimetricSpec=colorimetric_spec,
        standardizationSpecs=specs_for_rows(c, chk["rows"]),
        executionModes=dict(
            prepMode=c["prepMode"],
            titrationMode=c["titMode"],
            uvVisMode="instrument_sim",
            hasTitration=has_tit,
            hasUvVis=has_uv,
            hasColorimetric=has_color,
            colorimetricRequiresPhoto=has_color,
        ),
        beginnerSummary=_beginner_summary(c),
        origin="SIMULATED",
        version="cp-protocol/3",
    )
    out["beginnerSopGuide"] = sop_guide.build_beginner_sop_guide(c, out, c.get("manualSopGuide"))
    out["precisionEstimate"] = precision_sim.estimate_precision(c, out)
    return out
