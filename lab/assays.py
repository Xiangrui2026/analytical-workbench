"""Composable liquid-sample assays. Only data enters the numerical simulator.

Each measurand has its own reporting basis. The program supplies x1..xN as
opaque internal keys, so a model cannot use an analyte name to overwrite
configuration fields. No executable expressions or instrument instructions.
"""

from __future__ import annotations

import math
import re

PROFILE = "composed"
# g/L per unit. For titration, E is g per mole of NaOH equivalent.
UNITS = {"g/L": 1, "mg/L": 0.001, "µg/L": 0.000001, "g/100 mL": 10}
AMINO = "Asp Glu Ser Thr Gly Ala Lys Pro Val Met Ile Leu Phe His Arg Tyr (Cys)2".split()
LIMITS = {"aliquot": (0.05, 50), "titrant": (5, 500), "dilution": (1, 1000)}
DEFAULT = dict(aliquot=2.5, titrant=100, dilution=20)
MODEL = "仅做数值可行性研究。浓度、组成、响应和干扰为情景假设。未验证提取与分离、终点化学或真实样品，不据此判定合格。"


def expect(condition, message):
    if not condition:
        raise ValueError(message)


def text(value, field, limit=100):
    expect(
        isinstance(value, str) and 0 < len(value.strip()) <= limit,
        f"请提供{field}（不超过 {limit} 字）。",
    )
    return value.strip()


def number(value, field, lo=1e-6, hi=1e7):
    if isinstance(value, str) and re.fullmatch(r"[+-]?\d+\.?\d*(?:[eE][+-]?\d+)?", value.strip()):
        value = float(value)
    expect(type(value) in (float, int) and lo <= value <= hi, f"{field} 需为 {lo:g}–{hi:g} 之间的数字。")
    return value


def key(i):
    return f"x{i + 1}"


def targets(c):
    return {key(i): t for i, t in enumerate(c["assays"])}


def names(c):
    return "、".join(t["name"] for t in c["assays"])


def technique(c):
    return " + ".join(
        dict.fromkeys(
            "电位滴定"
            if t["kind"] == "titration"
            else "分离后分项外标"
            if t.get("components")
            else "外标工作曲线"
            for t in c["assays"]
        )
    )


def method(c):
    return "+".join(dict.fromkeys("M25" if t["kind"] == "titration" else "M24" for t in c["assays"]))


def parameters(c):
    return sorted(
        {
            p
            for t in c["assays"]
            for p in (("aliquot", "titrant") if t["kind"] == "titration" else ("dilution",))
        }
    )


def portions(c):
    for b, t in targets(c).items():
        tit = t["kind"] == "titration"
        take = c["aliquot"] if tit else 10 / c["dilution"]
        volume = max(25, take) if tit else 10
        copies = 1 + int(c["spike"])
        yield dict(
            channel=b,
            label=t["name"],
            sourceMl=take,
            workingMl=volume,
            dilution=volume / take,
            copies=copies,
            perRunMl=take * copies,
        )


def per_ml(c, t):
    """Reported concentration corresponding to 1 mL of net titrant."""
    return c["titrant"] * t["equivalent"] / (1000 * c["aliquot"] * UNITS[t["unit"]])


def fractions(t):
    # Fixed, non-uniform *synthetic* composition. No experimental values used.
    items = t.get("components") or [t["name"]]
    weights = [1 + (i * 7 % 11) / 5 for i in range(len(items))]
    return {s: w / sum(weights) for s, w in zip(items, weights, strict=True)}


def hints(task, matrix):
    """Measurand guidance for ambiguous food terms, not a closed method list."""
    soy = bool(re.search(r"酱油|生抽|老抽|soy\s*sauce", task + " " + matrix, re.I))
    nitrogen = bool(re.search(r"氨基(?:酸)?(?:态|态的)?氮|amino(?: acid)? nitrogen", task, re.I))
    hydrolysis = bool(re.search(r"水解|总氨基酸|结合态|氨基酸总量|hydrolys", task, re.I))
    free = bool(re.search(r"氨基酸(?!态?氮)|amino acids?\b(?! nitrogen)", task, re.I)) and not hydrolysis
    acid = bool(re.search(r"总酸|可滴定酸|滴定酸度|total acid|titratable acid", task, re.I))
    return dict(soy=soy, free=free, acid=acid, nitrogen=nitrogen, hydrolysis=hydrolysis)


def suggestions(info):
    items = []
    if info["soy"] and info["free"]:
        items.append(
            dict(
                name="游离氨基酸（17 项之和）",
                kind="curve",
                unit="g/L",
                estimate=40,
                top=5,
                components=AMINO,
                method="去蛋白后分离，独立标定各组分并求和。P33 仅支持方法依据与组分范围。",
            )
        )
    if info["acid"]:
        items.append(
            dict(
                name="总酸（以乳酸计）",
                kind="titration",
                unit="g/L",
                estimate=15,
                equivalent=90,
                endpoint=8.2,
                method="NaOH 固定终点电位滴定，扣除同程空白。按乳酸当量表示，不区分各酸。",
            )
        )
    return items


def normalize(raw, info):
    expect(type(raw) is list and 1 <= len(raw) <= 8, "请为每个目标定义 assays，支持 1–8 路。")
    results = []
    for pos, row in enumerate(raw, 1):
        expect(isinstance(row, dict), "assays 中每一项应为一个对象。")
        t = dict(row)
        name = t["name"] = text(t.get("name"), "报告项目", 60)
        t["method"] = text(t.get("method"), "方法和适用前提", 360)
        t["kind"] = text(t.get("kind"), "响应模型").lower()
        u = text(t.get("unit"), "报告单位").replace(" ", "").replace("μ", "µ").lower()
        t["unit"] = next((s for s in UNITS if s.replace(" ", "").lower() == u), None)
        expect(t["unit"], "报告单位请用 g/L、mg/L、µg/L 或 g/100 mL。")
        t["estimate"] = number(t.get("estimate"), name + " 情景浓度")
        fields = {"name", "method", "kind", "unit", "estimate"}
        if t["kind"] == "curve":
            parts = t.get("components", [])
            expect(isinstance(parts, list) and len(parts) <= 24, "请逐一列出至多 24 个分离组分。")
            parts = [text(v, "组分名", 36) for v in parts]
            expect(len({s.casefold() for s in parts}) == len(parts), "分离组分不能重复。")
            if parts:
                n = re.search(r"(\d+)\s*(?:项|种|组分)", name)
                expect(not n or int(n[1]) == len(parts), "合计项目名中的数量与组分清单不一致。")
                t["components"] = parts
            t["top"] = number(t.get("top", t["estimate"] / 10), name + " 校准上限")
            fields.update(("top", "components"))
        elif t["kind"] == "titration":
            t["equivalent"] = number(t.get("equivalent"), name + " 每 mol 碱的折算克数", 0.01, 5000)
            t["endpoint"] = number(t.get("endpoint"), name + " 终点 pH", 0.1, 13.9)
            if "乳酸" in name:
                expect(
                    math.isclose(t["equivalent"], 90, rel_tol=0.002),
                    "以乳酸计请使用约 90 g/mol 碱的当量。",
                )
            fields.update(("equivalent", "endpoint"))
        else:
            raise ValueError("当前数值模型支持 curve 或 titration。无法表达时给出仅供研究的方案。")
        expect(not set(t) - fields, f"第 {pos} 路含额外字段，请只描述方法与假设。")
        results.append(t)
    expect(len({t["name"].casefold() for t in results}) == len(results), "请合并重复的报告项目。")

    def matches(pattern):
        return [r for r in results if re.search(pattern, r["name"], re.I)]

    if info["acid"]:
        acids = matches(r"总酸|可滴定酸|滴定酸度|total acid|titratable acid")
        expect(
            acids and all(t["kind"] == "titration" for t in acids),
            "请单列可滴定总酸与折算基准，不能用强酸或单一酸替代。",
        )
        if info["soy"]:
            expect(
                all(
                    t["endpoint"] == 8.2 and re.search(r"计|当量|equiv", t["name"], re.I) for t in acids
                ),
                "酱油总酸本次模拟以 pH 8.2 为终点，名称中注明折算基准。",
            )
    if info["free"] and info["soy"]:
        aa = matches(r"游离氨基酸|free amino acids?")
        expect(
            aa and all(t["kind"] == "curve" and len(t.get("components", [])) >= 2 for t in aa),
            "请说明游离氨基酸的分离组分与合计口径，不能以氨基酸态氮代替。",
        )
        expect(
            not matches(r"氨基酸态氮|amino acid nitrogen") or info["nitrogen"],
            "未要求氨基酸态氮，不得替换测定目标。",
        )
    if info["nitrogen"]:
        expect(matches(r"氨基(?:酸)?态?氮|amino(?: acid)? nitrogen"), "未保留氨基酸态氮指标。")
    if info["hydrolysis"]:
        expect(matches(r"水解|总氨基酸|氨基酸总量|结合态|hydrolys"), "未保留水解或结合态目标。")
    return results


def configure(c, raw, info):
    assays = normalize(raw, info)
    d = c | DEFAULT | dict(profile=PROFILE, assays=assays)
    for k, t in targets(d).items():
        d[k] = t["estimate"]
    if d["name"] == "水样多组分分析":
        d["name"] = names(d) + " · 方法研究"
    return d


def check_config(c):
    expect(
        c.get("assays") and c["assays"] == normalize(c["assays"], hints(c["task"], c["matrix"])),
        "方法定义发生变化。",
    )
    for k in targets(c):
        number(c.get(k), k + " 模拟浓度")
    for k in parameters(c):
        number(c[k], k, *LIMITS[k])
