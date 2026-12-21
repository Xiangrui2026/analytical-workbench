"""Material balance and procedures shared by proposed and frozen methods."""

from __future__ import annotations

import math

import assays as a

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
    for b, t in a.targets(c).items():
        if t["kind"] == "titration":
            tit += 1
            continue
        count += 1
        for i, v in enumerate(POINTS[1:], 1):
            mix += solution(
                b + f"s{i}", "curveMix", f"{t['name']} · S{i}", 500, 100 * v, max(10, n * 2), "% FS"
            )
        water += n * 2  # S0
    if tit:
        final = 50 * math.ceil(20 * phases * n * tit / 50)
        v = solution("naoh", "naoh", "NaOH 工作液", 1000, c["titrant"], final, "mmol/L")
        stock("naoh", "NaOH 母液 1000 mmol/L", v)
        stock("naohref", "独立核查与加标包 · NaOH", n * tit * phases, "份")
    if count:
        stock("curveMix", "按通道配套的混合外标母液 · 虚拟", mix)
        stock("curveRef", "独立核查与加标标准 · 虚拟", n * count * phases, "份")
    for p in a.portions(c):
        water += n * (p["workingMl"] - p["sourceMl"]) * p["copies"]
    stock("negative", "阴性模拟基质对照", n * (count + tit), "份")
    stock("water", "稀释用水", water)
    return rows, demand


def check(c):
    tests = []

    def add(name, passed, detail):
        tests.append(dict(name=name, ok=passed, detail=detail))

    for b, t in a.targets(c).items():
        if t["kind"] == "curve":
            f = c[b] / c["dilution"] / t["top"]
            upper = 0.85 if c["spike"] else 1
            add(
                t["name"], 0.10 <= f <= upper, f"预计占校准上限 {f * 100:.3g}%，需 10–{upper * 100:g}%。"
            )
        else:
            net = c[b] / a.per_ml(c, t)
            upper = 15.8 if c["spike"] else 18
            add(t["name"], 0.5 <= net <= upper, f"净耗 {net:.4g} mL，需 0.5–{upper:g} mL。")
    per = sum(x["perRunMl"] for x in a.portions(c))
    volume = per * (c["n"] + (0 if c.get("routine") else 3))
    add("原样用量", volume <= c["sampleMl"], f"需 {volume:.6g} mL，可用 {c['sampleMl']:g} mL。")
    rows, required = kit(c)
    result = dict(
        ok=all(r["ok"] for r in tests), constraints=tests, volume=volume, rows=rows, required=required
    )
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
    if t["kind"] == "curve":
        scope = "，分项为 " + "、".join(t["components"]) if t.get("components") else ""
        return f"{t['name']} / {t['unit']}{scope}。"
    return f"{t['name']} / {t['unit']}，pH {t['endpoint']:g}，每 mol NaOH 折算 {t['equivalent']:g} g。"


def plan(c):
    references = {"G03", "G04"}
    notes = []
    branches = []
    readings = []
    steps = [
        "核对样品来源，混匀后独立分样。",
        "核查试剂、批号与量具。按配液表移取、定容、混匀并独立标定。分路做全程空白和阴性基质对照。",
    ]
    if c["spike"]:
        steps.append(
            "每路另取等量原样，在处理前加入独立标准，维持相同终体积。回收率按净增量除以加入量计算。"
        )
    for b, t in a.targets(c).items():
        name = t["name"]
        tit = t["kind"] == "titration"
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
        if "游离氨基酸" in name and a.hints(c["task"], c["matrix"])["soy"]:
            refs.update(("P33", "S17"))
            notes.append(
                "P33 仅参考酱油分离与分项分析。Lin 等，Foods，2026，DOI 10.3390/foods15040706。"
            )
            notes.append("本次只计算列出的游离组分之和，不代表氨基酸态氮、水解氨基酸总量或整瓶质量。")
        references.update(refs)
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
            steps.append(
                f"{name}　独立取原样 {c['aliquot']:g} mL，以无二氧化碳水补至 {max(25, c['aliquot']):g} mL。校核电极，搅拌，按标定 NaOH（名义 {c['titrant']:g} mmol/L）滴至 pH {t['endpoint']:g}。同体积空白。净耗 = 终读 − 初读 − 空白。"
                f"结果（g/L）= 净耗(mL) × 标定值(mmol/L) × {t['equivalent']:g} ÷ (1000 × {c['aliquot']:g} mL)，折为 {t['unit']}。核查量等效 8 mL 名义滴定液。"
                + ("加标量等效 2 mL 名义滴定液。" if spike else "")
            )
            for role, caption in ROLES[: 2 + int(spike)]:
                readings.append(dict(key=b + "_" + role, label=name + " · " + caption))
        else:
            spans = "、".join(f"{part} {frac * t['top']:.5g}" for part, frac in a.fractions(t).items())
            steps.append(
                f"{name}　总稀释 {c['dilution']:g} 倍，含处理试剂及定容，试液终体积 10 mL。分项校准上限（{t['unit']}）为 {spans}。"
                "以各自上限为 100% FS。S0 空白，混标 S1–S5 分别为 10、25、50、75、100% FS。各项按独立响应 y = kx + b 拟合，逐项反算乘回稀释倍数，最后求和。独立核查 45% FS。"
                + ("加标 15% FS。" if spike else "")
            )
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
            f"核查及回收偏差 ≤ {c['tolerance']:g}%，平行 RSD ≤ {c['maxRsd']:g}%，外标 R² ≥ {c['minR2']:g}。超范围或质控失控则暂停。"
            "记录单位、母液与处理批次，保留原始读数及复算依据。",
        ]
    )
    return check(c) | dict(
        routes=branches,
        refs=sorted(references),
        notes=notes,
        sop=steps,
        sequenceIndex=seq,
        manual=readings,
        origin="SIMULATED",
        version="cp-protocol/3",
    )
