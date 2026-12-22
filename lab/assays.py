"""Composable liquid and solid-sample assays (M24, M25, M26). Only data enters the simulator.

Each measurand has its own reporting basis. The program supplies x1..xN as
opaque internal keys, so a model cannot use an analyte name to overwrite
configuration fields. No executable expressions or instrument instructions.
"""

from __future__ import annotations

import math
import re

PROFILE = "composed"
# g/L per liquid unit. For titration, E is g per mole of NaOH equivalent.
UNITS = {"g/L": 1, "mg/L": 0.001, "µg/L": 0.000001, "g/100 mL": 10, "ppm": 0.001}
# g analyte per g solid sample; None denotes per-tablet mass basis (mg/tablet).
SOLID_UNITS = {
    "mg/kg": 1e-6,
    "µg/g": 1e-6,
    "g/kg": 1e-3,
    "mg/g": 1e-3,
    "g/100 g": 1e-2,
    "mg/tablet": None,
}
COLOR_CHANNELS = ("auto", "R", "G", "B", "apparent_abs")
TITRATION_TYPES = {
    "acid_base": "酸碱滴定",
    "redox": "氧化还原滴定",
    "complexometric": "络合滴定（EDTA）",
    "precipitation": "沉淀滴定",
}
PHOTOMETRY_TYPES = {
    "uv_vis": "直接紫外-可见光度法",
    "chromogenic": "显色分光光度法",
    "enzymatic": "酶法/衍生光度法",
    "smart_color": "手机数字图像比色",
}
AMINO = "Asp Glu Ser Thr Gly Ala Lys Pro Val Met Ile Leu Phe His Arg Tyr (Cys)2".split()
LIMITS = {
    "aliquot": (0.05, 50),
    "titrant": (5, 500),
    "dilution": (1, 1000),
    "sampleMassG": (0.01, 50),
    "extractMl": (1, 1000),
}
DEFAULT = dict(aliquot=2.5, titrant=100, dilution=20, sampleMassG=1.0, extractMl=50.0)
MODEL = "仅做数值可行性研究。浓度、组成、响应和干扰为情景假设。未验证提取与分离、终点化学或真实样品，不据此判定合格。"


def expect(condition, message):
    if not condition:
        raise ValueError(message)


FORBIDDEN_ASSAY_KEYS = frozenset(
    {
        "raw",
        "readings",
        "measured",
        "measurements",
        "observations",
        "ok",
        "passed",
        "pass",
        "eligible",
        "status",
        "verdict",
        "approval",
        "approved",
        "approve",
        "override",
        "inventory",
        "stock",
        "stocks",
        "tolerance",
        "maxrsd",
        "minr2",
        "acceptance",
        "criteria",
        "seed",
        "fault",
        "stagefault",
        "sampleml",
        "operator",
        "script",
        "code",
        "command",
        "exec",
        "eval",
        "url",
        "output",
    }
)


def text(value, field, limit=100, clip=False):
    expect(isinstance(value, str) and len(value.strip()) > 0, f"请提供{field}。")
    cleaned = value.strip()
    if clip and len(cleaned) > limit:
        cleaned = cleaned[: limit - 1].rstrip() + "…"
    expect(len(cleaned) <= limit, f"{field}不超过 {limit} 字。")
    return cleaned


def number(value, field, lo=1e-6, hi=1e7):
    if isinstance(value, str) and re.fullmatch(r"[+-]?\d+\.?\d*(?:[eE][+-]?\d+)?", value.strip()):
        value = float(value)
    expect(type(value) in (float, int) and lo <= value <= hi, f"{field} 需为 {lo:g}–{hi:g} 之间的数字。")
    return value


def key(i):
    return f"x{i + 1}"


def targets(c):
    return {key(i): t for i, t in enumerate(c["assays"])}


def is_solid(t):
    return t.get("sampleState") == "solid"


def has_solid(c):
    return any(is_solid(t) for t in c.get("assays", []))


def all_solid(c):
    items = c.get("assays", [])
    return bool(items) and all(is_solid(t) for t in items)


def working_unit(t):
    return "mg/L" if is_solid(t) else t["unit"]


def working_concentration(c, t, reported_value):
    """Convert reported concentration into final working-solution concentration."""
    if not is_solid(t):
        return reported_value / c["dilution"]
    if t["unit"] == "mg/tablet":
        extract_mg_l = reported_value * 1000.0 / c["extractMl"]
    else:
        g_per_g = SOLID_UNITS[t["unit"]]
        extract_mg_l = reported_value * g_per_g * 1e6 * c["sampleMassG"] / c["extractMl"]
    return extract_mg_l / c["dilution"]


def reported_from_working(c, t, working_value):
    """Back-calculate reported concentration from working-solution concentration."""
    if not is_solid(t):
        return working_value * c["dilution"]
    extract_mg_l = working_value * c["dilution"]
    if t["unit"] == "mg/tablet":
        return extract_mg_l * c["extractMl"] / 1000.0
    g_per_g = SOLID_UNITS[t["unit"]]
    return extract_mg_l * c["extractMl"] / (1e6 * c["sampleMassG"] * g_per_g)


def names(c):
    return "、".join(t["name"] for t in c["assays"])


def titrant_name(t):
    return t.get("titrantName") or "NaOH"


def endpoint_label(t):
    ep = t.get("endpoint")
    if isinstance(ep, (int, float)):
        return f"pH {ep:g}"
    return str(ep) if ep else "电位/指示剂终点"


def titration_type_label(t):
    tt = t.get("titrationType")
    return TITRATION_TYPES.get(tt, "化学滴定" if t.get("titrantName") else "电位滴定")


def photometry_type_label(t):
    pt = t.get("photometryType")
    if pt in PHOTOMETRY_TYPES:
        return PHOTOMETRY_TYPES[pt]
    if t["kind"] == "colorimetric":
        return "手机比色 / Smart Color"
    return "分离后分项外标" if t.get("components") else "UV-Vis / 外标工作曲线"


def technique(c):
    def label_for(t):
        if t["kind"] == "titration":
            base = titration_type_label(t)
            tn = t.get("titrantName")
            return f"{base}（{tn}）" if tn else base
        return photometry_type_label(t)

    return " + ".join(dict.fromkeys(label_for(t) for t in c["assays"]))


def _normalize_titration_type(val):
    if val is None:
        return None
    s = str(val).strip().lower().replace("-", "_").replace(" ", "_")
    aliases = {
        "acid": "acid_base",
        "acidbase": "acid_base",
        "酸碱": "acid_base",
        "酸碱滴定": "acid_base",
        "iodometric": "redox",
        "fehling": "redox",
        "permanganate": "redox",
        "氧化还原": "redox",
        "氧化还原滴定": "redox",
        "碘量法": "redox",
        "edta": "complexometric",
        "chelatometric": "complexometric",
        "络合": "complexometric",
        "络合滴定": "complexometric",
        "配位滴定": "complexometric",
        "argentometric": "precipitation",
        "mohr": "precipitation",
        "volhard": "precipitation",
        "沉淀": "precipitation",
        "沉淀滴定": "precipitation",
        "银量法": "precipitation",
    }
    mapped = aliases.get(s, s)
    return mapped if mapped in TITRATION_TYPES else None


def _normalize_photometry_type(val):
    if val is None:
        return None
    s = str(val).strip().lower().replace("-", "_").replace(" ", "_")
    aliases = {
        "uv": "uv_vis",
        "uvvis": "uv_vis",
        "direct": "uv_vis",
        "紫外可见": "uv_vis",
        "直接光度法": "uv_vis",
        "colorimetric": "chromogenic",
        "显色": "chromogenic",
        "显色光度法": "chromogenic",
        "enzyme": "enzymatic",
        "derivatization": "enzymatic",
        "酶法": "enzymatic",
        "衍生光度法": "enzymatic",
        "smartcolor": "smart_color",
        "smartphone": "smart_color",
        "手机比色": "smart_color",
    }
    mapped = aliases.get(s, s)
    return mapped if mapped in PHOTOMETRY_TYPES else None


def apply_override(c):
    """Apply candidate-level principle override idempotently."""
    override_kind = c.get("kind")
    if not override_kind or not c.get("assays"):
        return c
    target_kind = _normalize_kind(override_kind)
    out_assays = []
    for t in c["assays"]:
        nt = dict(t)
        if nt["kind"] != target_kind:
            nt["kind"] = target_kind
            if target_kind == "titration":
                for k in (
                    "top",
                    "components",
                    "reagent",
                    "colorChannel",
                    "threshold",
                    "retestHalfWidth",
                    "confirmatoryMethod",
                    "photometryType",
                    "wavelengthNm",
                ):
                    nt.pop(k, None)
                nt["equivalent"] = c.get("equivalent") or nt.get("equivalent") or 90.0
                nt["endpoint"] = c.get("endpoint") or nt.get("endpoint") or "电位/指示剂终点"
                tt = _normalize_titration_type(c.get("titrationType") or nt.get("titrationType"))
                if tt:
                    nt["titrationType"] = tt
                if c.get("titrantName"):
                    nt["titrantName"] = c["titrantName"]
                elif "titrantName" not in nt:
                    nt["titrantName"] = "标准滴定液"
                nt["method"] = (
                    f"{titration_type_label(nt)}（{titrant_name(nt)}，{endpoint_label(nt)}，折算系数 {nt['equivalent']:g} g/mol），"
                    "扣除空白后按当量回算；选择性与终点须实样验证。"
                )
            elif target_kind == "curve":
                for k in (
                    "equivalent",
                    "endpoint",
                    "titrantName",
                    "titrationType",
                    "colorChannel",
                    "threshold",
                    "retestHalfWidth",
                    "confirmatoryMethod",
                ):
                    nt.pop(k, None)
                default_top = working_concentration(c, nt, nt["estimate"]) * 2.0
                nt["top"] = c.get("top") or nt.get("top") or round(default_top, 6)
                pt = _normalize_photometry_type(c.get("photometryType") or nt.get("photometryType"))
                if pt:
                    nt["photometryType"] = pt
                if c.get("wavelengthNm"):
                    nt["wavelengthNm"] = c["wavelengthNm"]
                if c.get("reagent"):
                    nt["reagent"] = c["reagent"]
                wl_str = f"（{nt['wavelengthNm']:g} nm）" if nt.get("wavelengthNm") else ""
                nt["method"] = f"{photometry_type_label(nt)}{wl_str}，6 点外标线性拟合反算；基质干扰与分离前提须实样验证。"
            elif target_kind == "colorimetric":
                for k in ("equivalent", "endpoint", "titrantName", "titrationType", "components", "wavelengthNm", "photometryType"):
                    nt.pop(k, None)
                default_top = working_concentration(c, nt, nt["estimate"]) * 2.0
                nt["top"] = c.get("top") or nt.get("top") or round(default_top, 6)
                nt["reagent"] = c.get("reagent") or nt.get("reagent") or "专用显色体系"
                nt["colorChannel"] = c.get("colorChannel") or nt.get("colorChannel") or "auto"
                if c.get("threshold") is not None:
                    nt["threshold"] = float(c["threshold"])
                if c.get("retestHalfWidth") is not None:
                    nt["retestHalfWidth"] = float(c["retestHalfWidth"])
                elif nt.get("threshold") is not None and "retestHalfWidth" not in nt:
                    nt["retestHalfWidth"] = round(nt["threshold"] * 0.15, 6)
                nt["method"] = "同图空白与 6 档标准色手机比色（M26），表观吸光度线性拟合；临界与高侧转精密确认。"
        else:
            if target_kind == "titration":
                if c.get("equivalent"):
                    nt["equivalent"] = c["equivalent"]
                if c.get("endpoint") is not None:
                    nt["endpoint"] = c["endpoint"]
                if c.get("titrantName"):
                    nt["titrantName"] = c["titrantName"]
                tt = _normalize_titration_type(c.get("titrationType"))
                if tt:
                    nt["titrationType"] = tt
            elif target_kind in ("curve", "colorimetric"):
                if c.get("top"):
                    nt["top"] = c["top"]
                if c.get("wavelengthNm"):
                    nt["wavelengthNm"] = c["wavelengthNm"]
                if c.get("reagent"):
                    nt["reagent"] = c["reagent"]
                pt = _normalize_photometry_type(c.get("photometryType"))
                if pt:
                    nt["photometryType"] = pt
        out_assays.append(nt)
    return c | {"assays": out_assays}


def method(c):
    codes = {"titration": "M25", "colorimetric": "M26", "curve": "M24"}
    return "+".join(dict.fromkeys(codes[t["kind"]] for t in c["assays"]))


def parameters(c):
    params = set()
    for t in c["assays"]:
        if t["kind"] == "titration":
            params.update(("aliquot", "titrant"))
        else:
            params.add("dilution")
        if is_solid(t):
            params.update(("sampleMassG", "extractMl"))
    return sorted(params)


def portions(c):
    for b, t in targets(c).items():
        tit = t["kind"] == "titration"
        copies = 1 + int(c["spike"])
        if is_solid(t):
            mass = c["sampleMassG"]
            extract = c["extractMl"]
            yield dict(
                channel=b,
                label=t["name"],
                sampleState="solid",
                sampleMassG=mass,
                extractMl=extract,
                sourceMl=mass,
                workingMl=extract,
                dilution=c["dilution"] if not tit else extract / c["aliquot"],
                copies=copies,
                perRunMl=mass * copies,
                perRunG=mass * copies,
            )
            continue
        take = c["aliquot"] if tit else 10 / c["dilution"]
        volume = max(25, take) if tit else 10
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
    if not is_solid(t):
        return c["titrant"] * t["equivalent"] / (1000 * c["aliquot"] * UNITS[t["unit"]])
    ratio = c["extractMl"] / c["aliquot"]
    if t["unit"] == "mg/tablet":
        return (c["titrant"] * t["equivalent"] / 1000.0) * ratio
    return (c["titrant"] * t["equivalent"] / 1e6) * ratio / (c["sampleMassG"] * SOLID_UNITS[t["unit"]])


def fractions(t):
    # Fixed, non-uniform *synthetic* composition. No experimental values used.
    items = t.get("components") or [t["name"]]
    weights = [1 + (i * 7 % 11) / 5 for i in range(len(items))]
    return {s: w / sum(weights) for s, w in zip(items, weights, strict=True)}


def hints(task, matrix):
    """Measurand guidance for ambiguous food/solid/colorimetric terms, not a closed method list."""
    combined = task + " " + matrix
    soy = bool(re.search(r"酱油|生抽|老抽|soy\s*sauce", combined, re.I))
    nitrogen = bool(re.search(r"氨基(?:酸)?(?:态|态的)?氮|amino(?: acid)? nitrogen", task, re.I))
    hydrolysis = bool(re.search(r"水解|总氨基酸|结合态|氨基酸总量|hydrolys", task, re.I))
    free = bool(re.search(r"氨基酸(?!态?氮)|amino acids?\b(?! nitrogen)", task, re.I)) and not hydrolysis
    acid = bool(re.search(r"总酸|可滴定酸|滴定酸度|total acid|titratable acid", task, re.I))
    colorimetric = bool(
        re.search(
            r"手机比色|拍照比色|拍照测色|智能比色|手机测色|手机拍照|smart\s*color|比色法|colorimetr",
            combined,
            re.I,
        )
    )
    solid = bool(
        re.search(
            r"固体|粉末|粉剂|药片|片剂|一片|[Cc维钙铁]片|制剂|土壤|泥土|奶粉|茶叶|称样|提取|tablet|powder|soil|solid|supplement",
            combined,
            re.I,
        )
    )
    vitc = bool(re.search(r"维\s*C|维生素\s*C|抗坏血酸|vitamin\s*c|ascorbic", combined, re.I))
    iron = bool(re.search(r"三价铁|铁|(?<![a-z])(?:fe|ferric|iron)(?![a-z])", combined, re.I))
    nitrite = bool(re.search(r"亚硝酸盐|亚硝酸|nitrite", combined, re.I))
    glucose = bool(re.search(r"葡萄糖|血糖|glucose|dextrose", combined, re.I))
    calcium = bool(re.search(r"补钙|钙片|钙离子|(?<![a-z])ca2?\+?(?![a-z])|calcium", combined, re.I))
    return dict(
        soy=soy,
        free=free,
        acid=acid,
        nitrogen=nitrogen,
        hydrolysis=hydrolysis,
        colorimetric=colorimetric,
        solid=solid,
        vitc=vitc,
        iron=iron,
        nitrite=nitrite,
        glucose=glucose,
        calcium=calcium,
    )


def suggestions(info):
    items = []
    if info.get("soy") and info.get("free"):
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
    if info.get("acid"):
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
    if items:
        return items
    if info.get("glucose"):
        solid = info.get("solid", False)
        entry = dict(
            name="葡萄糖",
            kind="colorimetric" if info.get("colorimetric") else "curve",
            unit="g/kg" if solid else "g/L",
            estimate=50.0 if solid else 10.0,
            top=2.0,
            method="UV-Vis 酶偶联显色（GOD-POD / DNS）外标定量，并与氧化还原滴定法（碘量/斐林法 M25）并列模拟比较。",
        )
        if solid:
            entry["sampleState"] = "solid"
        if info.get("colorimetric"):
            entry.update(
                reagent="GOD-POD 酶显色体系",
                colorChannel="G",
                threshold=40.0 if solid else 8.0,
                retestHalfWidth=6.0 if solid else 1.2,
                confirmatoryMethod="UV-Vis 505 nm 或氧化还原滴定确认",
            )
        items.append(entry)
    elif info.get("vitc"):
        solid = info.get("solid", False)
        if info.get("colorimetric"):
            entry = dict(
                name="维生素C（抗坏血酸）",
                kind="colorimetric",
                unit="mg/tablet" if solid else "mg/L",
                estimate=100 if solid else 200,
                top=50 if solid else 40,
                reagent="2,6-二氯酚靛酚 / 显色比色体系",
                colorChannel="auto",
                threshold=80 if solid else 150,
                retestHalfWidth=12 if solid else 20,
                confirmatoryMethod="UV-Vis 精密光度法或滴定法确认",
                method="同图空白与 6 档标准色手机比色定量，表观吸光度线性拟合；临界或高侧转精密确认。",
            )
            if solid:
                entry["sampleState"] = "solid"
            items.append(entry)
        elif solid:
            items.append(
                dict(
                    name="维生素C（以抗坏血酸计）",
                    kind="titration",
                    sampleState="solid",
                    unit="mg/tablet",
                    estimate=100,
                    equivalent=176.12,
                    endpoint=8.0,
                    method="单片研磨溶解定容至提取液后移取滴定，扣除空白；需核查辅料酸碱干扰。",
                )
            )
        else:
            items.append(
                dict(
                    name="维生素C（抗坏血酸）",
                    kind="curve",
                    unit="mg/L",
                    estimate=200,
                    top=40,
                    method="稀释过滤后外标法定量，核查基质吸收与氧化稳定性。",
                )
            )
    elif info.get("nitrite"):
        items.append(
            dict(
                name="亚硝酸盐（以 NO₂⁻ 计）",
                kind="colorimetric" if info.get("colorimetric") else "curve",
                unit="mg/kg" if info.get("solid") else "mg/L",
                estimate=20 if info.get("solid") else 2.0,
                top=1.0 if info.get("solid") else 1.0,
                **(dict(sampleState="solid") if info.get("solid") else {}),
                **(
                    dict(
                        reagent="盐酸萘乙二胺偶氮显色体系",
                        colorChannel="G",
                        threshold=15 if info.get("solid") else 1.0,
                        retestHalfWidth=2.5 if info.get("solid") else 0.15,
                        confirmatoryMethod="UV-Vis 540 nm 精密光度法确认",
                    )
                    if info.get("colorimetric")
                    else {}
                ),
                method="重氮偶合显色，同图标准色系列比色测定；高色度或浊度样品先澄清并核查空白。",
            )
        )
    elif info.get("iron") and (info.get("colorimetric") or info.get("solid")):
        solid = info.get("solid", False)
        entry = dict(
            name="铁（以 Fe(III) 计）",
            kind="colorimetric" if info.get("colorimetric") else "curve",
            unit="mg/kg" if solid else "mg/L",
            estimate=250 if solid else 20.0,
            top=10.0 if solid else 40.0,
            method="酸性条件下硫氰酸盐显色，空白及 6 档标准同批校准；价态及原色干扰需另核。",
        )
        if solid:
            entry["sampleState"] = "solid"
        if info.get("colorimetric"):
            entry.update(
                reagent="硫氰酸盐显色体系",
                colorChannel="B",
                threshold=200 if solid else 15.0,
                retestHalfWidth=30 if solid else 2.5,
                confirmatoryMethod="UV-Vis 450 nm 精密光度法确认",
            )
        items.append(entry)
    elif info.get("calcium") and info.get("solid"):
        items.append(
            dict(
                name="钙（以 Ca 计）",
                kind="titration",
                titrationType="complexometric",
                titrantName="EDTA 二钠标准滴定液",
                endpoint="pH 12 钙指示剂终点",
                sampleState="solid",
                unit="mg/tablet",
                estimate=200.0,
                equivalent=40.078,
                method="固体补钙制剂研细称样酸溶定容，高 pH 掩蔽镁后用 EDTA 络合滴定，并与光度法对照；实样须核查共存金属干扰。",
            )
        )
    elif info.get("solid"):
        items.append(
            dict(
                name="固体目标分析物",
                kind="colorimetric" if info.get("colorimetric") else "curve",
                sampleState="solid",
                unit="mg/kg",
                estimate=200,
                top=10.0,
                **(
                    dict(
                        reagent="专用显色体系",
                        colorChannel="auto",
                        threshold=150,
                        retestHalfWidth=20,
                        confirmatoryMethod="UV-Vis 或独立精密法确认",
                    )
                    if info.get("colorimetric")
                    else {}
                ),
                method="称样提取定容澄清后稀释测定，外标法回算固体含量；提取效率须由实样加标验证。",
            )
        )
    return items


def _normalize_kind(raw_kind):
    k = text(raw_kind, "响应模型").lower().strip()
    aliases = {
        "m24": "curve",
        "external": "curve",
        "uv": "curve",
        "m25": "titration",
        "titrate": "titration",
        "m26": "colorimetric",
        "color": "colorimetric",
        "smart_color": "colorimetric",
        "smartcolor": "colorimetric",
        "比色": "colorimetric",
        "手机比色": "colorimetric",
    }
    return aliases.get(k, k)


def _normalize_unit(raw_unit, solid):
    u = text(raw_unit, "报告单位").replace(" ", "").replace("μ", "µ").replace("ug/", "µg/").lower()
    if solid:
        solid_aliases = {
            "mg/片": "mg/tablet",
            "mg/粒": "mg/tablet",
            "mg/颗": "mg/tablet",
            "mg/cap": "mg/tablet",
            "mg/capsule": "mg/tablet",
            "mg/pill": "mg/tablet",
            "%": "g/100 g",
            "%(w/w)": "g/100 g",
            "%w/w": "g/100 g",
            "w/w%": "g/100 g",
            "wt%": "g/100 g",
            "ppm": "mg/kg",
        }
        u = solid_aliases.get(u, u).replace(" ", "").lower()
    else:
        liquid_aliases = {
            "mg/ml": "g/L",
            "µg/ml": "mg/L",
            "ng/ml": "µg/L",
            "%": "g/100 mL",
            "%(w/v)": "g/100 mL",
            "%w/v": "g/100 mL",
        }
        u = liquid_aliases.get(u, u).replace(" ", "").lower()
    table = SOLID_UNITS if solid else UNITS
    matched = next((s for s in table if s.replace(" ", "").lower() == u), None)
    if solid:
        expect(matched, "固体样品报告单位请用 mg/kg、g/kg、mg/g、µg/g、g/100 g 或 mg/tablet。")
    else:
        expect(matched, "报告单位请用 g/L、mg/L、µg/L、g/100 mL 或 ppm。")
    return matched


def coerce_assay_list(raw):
    """Convert single assay dict or {'x1': {...}} / {'钙': {...}} map into a list of assay dicts."""
    if isinstance(raw, list):
        return raw
    if isinstance(raw, dict) and raw:
        single_markers = {"name", "analyte", "target", "kind", "type", "unit", "units", "estimate", "method", "principle"}
        if any(k in raw for k in single_markers):
            return [raw]
        if all(isinstance(v, dict) for v in raw.values()):
            items = []
            for k, v in raw.items():
                entry = dict(v)
                if not any(alias in entry for alias in ("name", "analyte", "target", "title", "item")):
                    if not re.fullmatch(r"x\d+", str(k), re.I):
                        entry["name"] = str(k)
                items.append(entry)
            return items
    return raw


def normalize(raw, info):
    raw = coerce_assay_list(raw)
    expect(type(raw) is list and 1 <= len(raw) <= 8, "请为每个目标定义 assays，支持 1–8 路。")
    results = []
    for pos, row in enumerate(raw, 1):
        expect(isinstance(row, dict), f"assays[{pos - 1}] 应为一个 JSON 对象。")
        forbidden = [k for k in row if str(k).lower() in FORBIDDEN_ASSAY_KEYS]
        expect(
            not forbidden,
            f"assays[{pos - 1}] 含不允许的越权或伪造数据字段：{', '.join(sorted(forbidden))}。",
        )
        t = dict(row)
        # Accept common LLM aliases for core fields.
        if "name" not in t:
            for alias in ("analyte", "target", "title", "item"):
                if alias in t and isinstance(t[alias], str) and t[alias].strip():
                    t["name"] = t.pop(alias)
                    break
        if "method" not in t:
            for alias in ("principle", "description", "procedure", "technique"):
                if alias in t and isinstance(t[alias], str) and t[alias].strip():
                    t["method"] = t.pop(alias)
                    break
        if "kind" not in t:
            for alias in ("type", "model"):
                if alias in t and isinstance(t[alias], str) and t[alias].strip():
                    t["kind"] = t.pop(alias)
                    break
            else:
                t["kind"] = "curve"
        if "unit" not in t and "units" in t:
            t["unit"] = t.pop("units")
        if "estimate" not in t:
            for alias in ("estimated", "concentration", "expected", "assumed"):
                if alias in t:
                    t["estimate"] = t.pop(alias)
                    break
        if "top" not in t:
            for alias in ("calMax", "calibrationTop", "upper", "rangeMax"):
                if alias in t:
                    t["top"] = t.pop(alias)
                    break

        name = t["name"] = text(t.get("name"), f"assays[{pos - 1}].name（报告项目）", 60, clip=True)
        t["method"] = text(
            t.get("method") or f"{name} 定量分析方法（模型未单独说明前提，需人工复核）",
            f"assays[{pos - 1}].method（方法和适用前提）",
            360,
            clip=True,
        )
        t["kind"] = _normalize_kind(t.get("kind"))
        state_val = t.get("sampleState")
        if state_val is not None:
            state_str = text(state_val, f"assays[{pos - 1}].sampleState（样品形态）", 30).lower()
            if state_str in ("固体", "片剂", "药片", "粉末", "颗粒", "半固体", "powder", "tablet", "capsule", "semi-solid", "semisolid"):
                state_str = "solid"
            elif state_str in ("液体", "溶液", "水样", "aqueous", "solution", "fluid"):
                state_str = "liquid"
            expect(state_str in ("liquid", "solid"), "sampleState 仅支持 liquid 或 solid。")
            t["sampleState"] = state_str
        elif info.get("solid") and not info.get("soy") and isinstance(t.get("unit"), str):
            u_probe = t["unit"].replace(" ", "").replace("μ", "µ").replace("ug/", "µg/").lower()
            if u_probe in ("mg/片", "mg/粒", "mg/颗", "mg/cap", "mg/capsule", "mg/pill", "%", "%(w/w)", "wt%") or any(
                s.replace(" ", "").lower() == u_probe for s in SOLID_UNITS
            ):
                t["sampleState"] = "solid"
        solid = is_solid(t)
        raw_unit = t.get("unit")
        if raw_unit is None:
            raw_unit = "mg/kg" if solid else "mg/L"
        t["unit"] = _normalize_unit(raw_unit, solid)
        t["estimate"] = number(t.get("estimate"), f"assays[{pos - 1}].estimate（{name} 情景浓度）")
        fields = {"name", "method", "kind", "unit", "estimate", "sampleState"}
        if t["kind"] == "curve":
            parts = t.get("components", [])
            expect(isinstance(parts, list) and len(parts) <= 24, "请逐一列出至多 24 个分离组分。")
            parts = [text(v, "组分名", 36, clip=True) for v in parts]
            expect(len({s.casefold() for s in parts}) == len(parts), "分离组分不能重复。")
            if parts:
                n = re.search(r"(\d+)\s*(?:项|种|组分)", name)
                expect(not n or int(n[1]) == len(parts), "合计项目名中的数量与组分清单不一致。")
                t["components"] = parts
            default_top = (
                working_concentration(DEFAULT, t, t["estimate"]) * 2
                if solid
                else t["estimate"] / 10
            )
            t["top"] = number(t.get("top", default_top), f"assays[{pos - 1}].top（{name} 校准上限）")
            if "photometryType" in t and t["photometryType"] is not None:
                pt = _normalize_photometry_type(t["photometryType"])
                if pt:
                    t["photometryType"] = pt
                else:
                    t.pop("photometryType", None)
            if "wavelengthNm" in t and t["wavelengthNm"] is not None:
                t["wavelengthNm"] = number(t["wavelengthNm"], name + " 测定波长 nm", 190, 1100)
            elif "wavelength" in t and t["wavelength"] is not None:
                t["wavelengthNm"] = number(t.pop("wavelength"), name + " 测定波长 nm", 190, 1100)
            if "reagent" in t and t["reagent"] is not None:
                t["reagent"] = text(t["reagent"], "显色/反应试剂", 80, clip=True)
            fields.update(("top", "components", "photometryType", "wavelengthNm", "reagent"))
        elif t["kind"] == "colorimetric":
            default_top = (
                working_concentration(DEFAULT, t, t["estimate"]) * 2
                if solid
                else t["estimate"] / 10
            )
            t["top"] = number(t.get("top", default_top), f"assays[{pos - 1}].top（{name} 比色校准上限）")
            if "reagent" in t and t["reagent"] is not None:
                t["reagent"] = text(t["reagent"], "显色体系", 80, clip=True)
            else:
                t["reagent"] = "专用显色体系"
            ch = t.get("colorChannel", "auto")
            if ch is None:
                ch = "auto"
            ch_str = text(ch, "比色通道", 24)
            matched_ch = next((c for c in COLOR_CHANNELS if c.lower() == ch_str.lower()), None)
            t["colorChannel"] = matched_ch or "auto"
            if "threshold" in t and t["threshold"] is not None:
                t["threshold"] = number(t["threshold"], name + " 初筛阈值")
                if "retestHalfWidth" in t and t["retestHalfWidth"] is not None:
                    t["retestHalfWidth"] = number(t["retestHalfWidth"], name + " 临界复测半宽")
                else:
                    t["retestHalfWidth"] = round(t["threshold"] * 0.15, 6)
            elif "retestHalfWidth" in t and t["retestHalfWidth"] is not None:
                t["retestHalfWidth"] = number(t["retestHalfWidth"], name + " 临界复测半宽")
            if "confirmatoryMethod" in t and t["confirmatoryMethod"] is not None:
                t["confirmatoryMethod"] = text(t["confirmatoryMethod"], "精密确认方法", 160, clip=True)
            fields.update(
                ("top", "reagent", "colorChannel", "threshold", "retestHalfWidth", "confirmatoryMethod")
            )
        elif t["kind"] == "titration":
            if "equivalent" not in t and "factor" in t:
                t["equivalent"] = t.pop("factor")
            t["equivalent"] = number(
                t.get("equivalent", 90.0),
                f"assays[{pos - 1}].equivalent（{name} 每 mol 滴定剂折算克数）",
                0.01,
                5000,
            )
            ep_raw = t.get("endpoint")
            if ep_raw is None:
                t["endpoint"] = "电位/指示剂终点"
            elif isinstance(ep_raw, (int, float)) or (
                isinstance(ep_raw, str)
                and re.fullmatch(r"[+-]?\d+\.?\d*", ep_raw.strip())
            ):
                t["endpoint"] = number(ep_raw, f"assays[{pos - 1}].endpoint（{name} 终点 pH）", 0.1, 13.9)
            else:
                t["endpoint"] = text(ep_raw, f"assays[{pos - 1}].endpoint（{name} 终点说明）", 60, clip=True)
            if "titrantName" in t and t["titrantName"] is not None:
                t["titrantName"] = text(t["titrantName"], "滴定剂名称", 40, clip=True)
            if "titrationType" in t and t["titrationType"] is not None:
                tt = _normalize_titration_type(t["titrationType"])
                if tt:
                    t["titrationType"] = tt
                else:
                    t.pop("titrationType", None)
            if "primaryStandard" in t and t["primaryStandard"] is not None:
                t["primaryStandard"] = text(t["primaryStandard"], "标定基准物质", 80, clip=True)
            if "standardMolarMass" in t and t["standardMolarMass"] is not None:
                t["standardMolarMass"] = number(t["standardMolarMass"], "基准物摩尔质量 g/mol", 1.0, 2000.0)
            if "standardRatio" in t and t["standardRatio"] is not None:
                t["standardRatio"] = number(t["standardRatio"], "标定计量比", 0.05, 20.0)
            if "standardIndicator" in t and t["standardIndicator"] is not None:
                t["standardIndicator"] = text(t["standardIndicator"], "标定指示剂", 80, clip=True)
            if "standardEndpoint" in t and t["standardEndpoint"] is not None:
                t["standardEndpoint"] = text(t["standardEndpoint"], "标定终点说明", 120, clip=True)
            if "乳酸" in name:
                expect(
                    math.isclose(t["equivalent"], 90, rel_tol=0.002),
                    "以乳酸计请使用约 90 g/mol 碱的当量。",
                )
            fields.update(
                (
                    "equivalent",
                    "endpoint",
                    "titrantName",
                    "titrationType",
                    "primaryStandard",
                    "standardMolarMass",
                    "standardRatio",
                    "standardIndicator",
                    "standardEndpoint",
                )
            )
        else:
            raise ValueError(
                f"assays[{pos - 1}].kind='{t['kind']}' 不受支持。当前数值模型支持 curve、titration 或 colorimetric。"
            )
        # Strip harmless extra metadata fields emitted by real LLMs (forbidden keys already rejected above).
        t = {k: v for k, v in t.items() if k in fields}
        results.append(t)
    # Automatically deduplicate repeated analyte names (real LLMs often list the same
    # analyte twice in `assays` when designing both titration and UV-Vis routes).
    deduped = []
    seen_names = set()
    for t in results:
        key = t["name"].casefold()
        if key not in seen_names:
            seen_names.add(key)
            deduped.append(t)
    results = deduped

    def matches(pattern):
        return [r for r in results if re.search(pattern, r["name"], re.I)]

    if info.get("acid"):
        acids = matches(r"总酸|可滴定酸|滴定酸度|total acid|titratable acid")
        expect(
            acids and all(t["kind"] == "titration" for t in acids),
            "请单列可滴定总酸与折算基准，不能用强酸或单一酸替代。",
        )
        if info.get("soy"):
            expect(
                all(
                    t["endpoint"] == 8.2 and re.search(r"计|当量|equiv", t["name"], re.I) for t in acids
                ),
                "酱油总酸本次模拟以 pH 8.2 为终点，名称中注明折算基准。",
            )
    if info.get("free") and info.get("soy"):
        aa = matches(r"游离氨基酸|free amino acids?")
        expect(
            aa and all(t["kind"] == "curve" and len(t.get("components", [])) >= 2 for t in aa),
            "请说明游离氨基酸的分离组分与合计口径，不能以氨基酸态氮代替。",
        )
        expect(
            not matches(r"氨基酸态氮|amino acid nitrogen") or info.get("nitrogen"),
            "未要求氨基酸态氮，不得替换测定目标。",
        )
    if info.get("nitrogen"):
        expect(matches(r"氨基(?:酸)?态?氮|amino(?: acid)? nitrogen"), "未保留氨基酸态氮指标。")
    if info.get("hydrolysis"):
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
