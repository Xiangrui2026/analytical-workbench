"""Compile bounded simulation plans, material balances and human-readable SOPs.

All quantities, buffers and kits here are synthetic scenario inputs. No device I/O.
"""

from __future__ import annotations

import json
import math
from pathlib import Path

import assay_plan
import assays
from standardization import specs_for_rows
import precision_sim
import sop_guide

DEFAULTS = json.loads(Path(__file__).with_name("profile.json").read_text(encoding="utf8"))
CATALOG = json.loads(Path(__file__).with_name("catalog.json").read_text(encoding="utf8"))
if CATALOG.get("schema") != 1:
    raise ValueError("不支持的模板库版本")
PROFILES = {p["id"]: p for p in CATALOG["profiles"]}
BRANCHES = {k: tuple(p["channels"]) for k, p in PROFILES.items()}
LABEL = {k: a["label"] for k, a in CATALOG["analytes"].items()}
UNITS = {k: a["unit"] for k, a in CATALOG["analytes"].items()}
UV = {
    "fe": (450, 80.0, "Fe-SCN", "硫氰酸盐显色包", "P15"),
    "cu": (560, 4.0, "Cu-BCA", "双喹啉甲酸显色包", "S07"),
}
LIMITS = {k: tuple(a["limits"]) for k, a in CATALOG["analytes"].items() if "limits" in a} | {
    "mixSec": (0.1, 30),
    "step": (0.005, 0.5),
    "path": (1, 50),
    "wlFe": (190, 1100),
    "wlCu": (190, 1100),
    "dilution": (1, 50),
    "aliquot": (1, 50),
    "titrant": (5, 500),
    "edta": (1, 50),
    "cuEdta": (0.05, 5),
    "maxRsd": (0.01, 30),
    "tolerance": (0.1, 30),
    "minR2": (0.80, 1),
    "blank": (0.0001, 0.2),
    "threshold": (0, 5000),
    "guard": (0, 5000),
    "seed": (1, 2000000000),
    "n": (1, 60),
    "sampleMl": (1, 1000000),
    "budget": (1, 200),
    "prepLimit": (0.01, 10),
}
CHOICES = {
    "profile": list(BRANCHES),
    "goal": ["balanced", "fast", "precise"],
    "scenario": ["precision", "ideal", "stress"],
    "prepMode": ["manual", "auto"],
    "titMode": ["manual", "auto"],
    "estimator": ["balance", "crossing"],
    "controller": ["adaptive", "fixed", "continuous", "threshold"],
    "fault": ["none", "stock", "matrix", "drift", "lag", "unknown", "interferent"],
    "stageFault": ["pre", "verify", "batch"],
}
ACTIONS = {
    "stock": "更换并重标共享工作液",
    "matrix": "增加基质匹配对照",
    "drift": "插入前后基线并校正",
    "lag": "延长混匀与稳定时间",
    "interferent": "增加正交选择性挑战",
}
TIT = ("acid", "total", "ca", "cu_tit")
CU = 63.546  # S15
# Mass basis constants for this synthetic water panel. See S08.
CA, MG, CACO3 = 40.078, 24.305, 100.087


def checked(raw):
    if not isinstance(raw, dict):
        raise ValueError("参数应为 JSON 对象。")
    c = DEFAULTS | raw
    if "titrationMode" in raw and raw["titrationMode"] is not None:
        c["titMode"] = raw["titrationMode"]
    if "uvVisMode" in raw and raw["uvVisMode"] is not None:
        if raw["uvVisMode"] != "instrument_sim":
            raise ValueError("UV-Vis 始终为仪器测定（uvVisMode 仅支持 instrument_sim），不支持手动 UV-Vis。")
        c["uvMode"] = "auto"
    if "activityModel" in raw and raw["activityModel"] is not None:
        if raw["activityModel"] not in ("ideal", "debye_huckel", "davies", "sit", "pitzer"):
            raise ValueError("activityModel 仅支持 ideal、debye_huckel、davies、sit 或 pitzer。")
    if "ionicStrength" in raw and raw["ionicStrength"] is not None:
        if type(raw["ionicStrength"]) not in (int, float) or not (0.0 <= float(raw["ionicStrength"]) <= 6.0):
            raise ValueError("ionicStrength 应在 0 与 6.0 mol/L 之间。")
    if "tempC" in raw and raw["tempC"] is not None:
        if type(raw["tempC"]) not in (int, float) or not (0.0 <= float(raw["tempC"]) <= 60.0):
            raise ValueError("tempC 应在 0 与 60 ℃ 之间。")
    if "methodNote" in raw and raw["methodNote"] is not None:
        if not isinstance(raw["methodNote"], str) or len(raw["methodNote"]) > 600:
            raise ValueError("methodNote 需为不超过 600 字的文本。")
    if c.get("uvMode", "auto") not in ("auto", "manual"):
        raise ValueError("光度读数方式无效。")
    if type(c.get("routine", False)) is not bool:
        raise ValueError("例行标记无效。")
    composed = c.get("profile") == assays.PROFILE
    if composed:
        c = assays.apply_override(c)
        assays.check_config(c)
    for k, (lo, hi) in LIMITS.items():
        if composed and k in assays.LIMITS:
            lo, hi = assays.LIMITS[k]
        if type(c[k]) not in (float, int) or not lo <= c[k] <= hi:
            raise ValueError(f"{k} 应在 {lo:g} 与 {hi:g} 之间")
    for k, options in CHOICES.items():
        if k == "profile" and composed:
            continue
        if c[k] not in options:
            raise ValueError(f"不支持的选项 {k}")
    if not isinstance(c["actions"], list) or any(k not in ACTIONS for k in c["actions"]):
        raise ValueError("无效的补充措施")
    for k in ("n", "seed"):
        if not float(c[k]).is_integer():
            raise ValueError(f"{k} 需要整数")
        c[k] = int(c[k])
    if type(c["spike"]) is not bool:
        raise ValueError("加标开关无效")
    for k in ("sample", "operator", "name", "matrix", "task"):
        if not isinstance(c[k], str) or not c[k].strip():
            raise ValueError("请填写项目、样品编号、基质、任务和操作人。")
    return c


def channels(c):
    if c["profile"] == assays.PROFILE:
        return tuple(assays.targets(c))
    return BRANCHES[c["profile"]]


def execution_modes(c):
    if c["profile"] == assays.PROFILE:
        has_tit = any(t["kind"] == "titration" for t in c.get("assays", []))
        has_uv = any(t["kind"] == "curve" for t in c.get("assays", []))
        has_color = any(t["kind"] == "colorimetric" for t in c.get("assays", []))
    else:
        active = channels(c)
        has_tit = any(b in TIT for b in active)
        has_uv = any(b in UV for b in active)
        has_color = False
    return dict(
        prepMode=c["prepMode"],
        titrationMode=c["titMode"],
        uvVisMode="instrument_sim",
        hasTitration=has_tit,
        hasUvVis=has_uv,
        hasColorimetric=has_color,
        colorimetricRequiresPhoto=has_color,
    )


def label(c, b):
    if c["profile"] == assays.PROFILE:
        return assays.targets(c)[b]["name"]
    return LABEL[b]


def unit(c, b):
    if c["profile"] == assays.PROFILE:
        return assays.targets(c)[b]["unit"]
    return UNITS[b]


def truth(c, b):
    if b == "cu_tit":
        return c["cu"]
    if b == "total":
        return (c["ca"] / CA + c["mg"] / MG) * CACO3
    return c[b]


def endpoint(c, b, value):
    molar = {"acid": 1, "total": CACO3, "ca": CA, "cu_tit": CU}[b]
    return value / molar * c["aliquot"] / c[{"acid": "titrant", "cu_tit": "cuEdta"}.get(b, "edta")]


def kit(c):
    if c["profile"] == assays.PROFILE:
        return assay_plan.kit(c)
    rows, demand = [], {}

    def stock(sku, name, qty, unit="mL"):
        demand[sku] = dict(sku=sku, name=name, qty=round(qty, 5), unit=unit)

    def solution(key, sku, label, strength, target, final, unit):
        transfer = round(final * target / strength, 6)
        rows.append(
            dict(
                key=key,
                sku=sku,
                label=label,
                strength=strength,
                target=target,
                transfer=transfer,
                final=final,
                unit=unit,
            )
        )
        return transfer

    n = c["n"] + (
        0 if c.get("routine") else 6
    )  # development adds three pilots and three independent challenges
    phases = 2 + int(c["spike"])
    for b in channels(c):
        if b in UV:
            _, top, _, reagent, _ = UV[b]
            strength = top * 5
            final = max(25, math.ceil(n * 1.2 / 5) * 5)
            qty = sum(
                solution(f"{b}{i}", b, f"{LABEL[b]} · S{i}", strength, top * x, final, "mg/L")
                for i, x in enumerate((0.1, 0.25, 0.5, 0.75, 1), 1)
            )
            stock(b, f"{LABEL[b]} 母液 {strength:g} mg/L", qty)
            stock(b + "kit", reagent, (n * (phases + 6)), "份")
            stock(b + "ref", LABEL[b] + " 独立核查液", n * (2 + int(c["spike"])))
    if any(b in TIT for b in channels(c)):
        acid = "acid" in channels(c)
        bas = "naoh" if acid else "edta"
        strength = 1000 if acid else 100
        label = "NaOH" if acid else "EDTA"
        copper = "cu_tit" in channels(c)
        factor = 1 if acid or copper else 2
        # Allocate one kit at preparation. Reserve the maximum volume for each burette cycle.
        final = 50 * math.ceil(factor * n * (20 * phases + 1) / 50)
        qty = solution(
            bas,
            bas,
            label + " 工作滴定液",
            strength,
            c["titrant" if acid else "cuEdta" if copper else "edta"],
            final,
            "mmol/L",
        )
        stock(bas, f"{label} 母液 {strength} mmol/L", qty)
        stock(bas + "ref", "独立核查与加标包 · " + label, factor * n * phases, "份")
        if not acid and not copper:
            stock("ph10", "硬度缓冲与指示剂包", n * phases, "份")
            stock("ph12", "钙选择性缓冲与指示剂包", n * phases, "份")
    stock("negative", "阴性模拟基质对照", n * len(channels(c)), "份")
    stock("water", "稀释用水", sum(x["final"] - x["transfer"] for x in rows) + 10 * n)
    return rows, list(demand.values())


def batch_check(c):
    """Only check the current lot against a locked procedure. Never choose a route."""
    if c.get("routine") is not True:
        raise ValueError("缺少复用批次标记。")
    if c["profile"] == assays.PROFILE:
        return assay_plan.check(c)
    checks = []
    volume = 0.0

    def check(name, ok, detail):
        checks.append(dict(name=name, ok=bool(ok), detail=detail))

    for b in channels(c):
        if b in UV:
            top = UV[b][1]
            value = c[b] / c["dilution"]
            upper = top * (0.85 if c["spike"] else 1)
            check(
                LABEL[b] + " · 稀释后范围",
                0.1 * top <= value <= upper,
                f"预估 {value:g} mg/L，允许 {top * 0.1:g}–{upper:g} mg/L（已留加标余量）。",
            )
            volume += (1 + c["spike"]) / c["dilution"]
        else:
            net = endpoint(c, b, truth(c, b))
            upper = 15.8 if c["spike"] else 18.0
            check(
                LABEL[b] + " · 净耗", 0.5 <= net <= upper, f"预计 {net:.4f} mL，允许 0.5–{upper:g} mL。"
            )
            if b == "ca":
                check("镁 · 差量", c["mg"] > 0.1, "当前差量情景要求镁浓度大于 0.1 mg/L。")
            volume += c["aliquot"] * (1 + c["spike"])
    total = round(volume * c["n"], 6)
    check("样量", total <= c["sampleMl"], f"本批需 {total:g} mL 原样，可用 {c['sampleMl']:g} mL。")
    rows, demand = kit(c)
    _, full = kit(c | {"routine": False})
    by_sku = {x["sku"]: x["qty"] for x in full}
    saved = [
        dict(sku=x["sku"], name=x["name"], unit=x["unit"], qty=round(by_sku[x["sku"]] - x["qty"], 5))
        for x in demand
        if by_sku[x["sku"]] > x["qty"]
    ]
    return dict(
        ok=all(q["ok"] for q in checks),
        constraints=checks,
        volume=total,
        rows=rows,
        required=demand,
        avoided=saved,
        avoidedSampleMl=round(volume * 3, 6),
        sequence=f"例行测定　沿用已批准方法。仅做本批 {c['n']} 次平行，逐次保留空白和独立核查。",
    )


def plan(c):
    if c.get("routine"):
        raise ValueError("例行批次不能重新设计。请建立新方案。")
    if c["profile"] == assays.PROFILE:
        return assay_plan.plan(c)
    route, refs, notes, checks, work, manual = (
        [],
        set("P02 P10 P24 P25 P27 P28 G03 G04 S01".split()),
        [],
        [],
        [],
        [],
    )
    rows, demand = kit(c)

    def check(test, passed, reason):
        checks.append(dict(name=test, ok=bool(passed), detail=reason))

    volume = 0
    for b in channels(c):
        title = LABEL[b]
        if b in UV:
            peak, top, method, _, source = UV[b]
            wave = c["wl" + b.title()]
            value = c[b] / c["dilution"]
            refs.update([source, "P14", "P21", "P22", "S02"])
            route += [
                [
                    "A",
                    title,
                    method + " · UV-Vis",
                    "定量与峰位复核",
                    "定标、基质加标、独立核查",
                    source + " · S02",
                ],
                [
                    "B",
                    title,
                    "受控图像 · RGB",
                    "快速定量候选",
                    "同图空白、标准与未知样，逐机校准",
                    "P14 · P21 · P22",
                ],
                ["C", title, "显色目视分档", "保留初筛", "临界、反光或超范围转独立复核", "P21 · G04"],
            ]
            check(
                title + " · 加标量程",
                top * 0.1 <= value <= top * (0.85 if c["spike"] else 1),
                f"预计 {value:g} mg/L，工作范围 {top * 0.1:g}–{top:g} mg/L。加标另留 15% 满量程。",
            )
            check(
                title + " · 波长",
                abs(wave - peak) <= 35,
                f"测量 {wave:g} nm，合成峰 {peak} nm。偏移超过 35 nm 时请重新扫描。",
            )
            check(
                title + " · 光度范围",
                0.1 <= c["path"] / 10 <= 2,
                f"光程 {c['path']:g} mm，情景模型支持 1–20 mm。",
            )
            notes.append(
                f"{title} 单独分样。记录原色、散射与显色时间。峰重叠或形态未知时改用独立原理，不能据此声称总量。"
            )
            work.append(
                f"{title} · {method}　空白 S0 与 S1–S5 同批显色。按 {c['dilution']:g} 倍稀释分样，以 {c['path']:g} mm 光程在 {wave:g} nm 读取并扫描。用 A = kC + b 反算，乘回稀释倍数。独立核查液为 {top * 0.45:g} mg/L。"
            )
            volume += 1.0 * (1 + c["spike"]) / c["dilution"]
        else:
            refs.update(["P04", "P06", "P07", "P12", "P23", "S03" if b == "acid" else "S04"])
            expected = endpoint(c, b, truth(c, b))
            check(
                title + " · 滴定量程",
                0.5 <= expected <= (15.8 if c["spike"] else 18),
                f"理论净耗 {expected:.4f} mL。20 mL 虚拟滴定管须留加标及终点余量。",
            )
            if b == "acid":
                title = "一元强酸"
                work.append(
                    "酸碱滴定　校准电极并测空白。按 1∶1 当量，以 pH 7 穿越点作理想终点。记录初读、终读和空白值。"
                )
                notes.append(
                    "排除其他酸、缓冲组分与 CO₂ 影响。滴定结果表征强酸当量，不能单独鉴别阴离子。"
                )
            elif b == "cu_tit":
                refs.update(["S04", "S15"])
                work.append(
                    "铜络合滴定　假定分离后的铜定量转为可滴定 Cu(II)。用独立空白修正，按 1∶1 计量，以净耗量和校准浓度换算铜质量浓度。"
                )
                notes.append(
                    "仅为单一金属仿真，条件常数 10¹² 和 pCu 8.3 为模型设定。实际水样应先验证选择性、分离回收和终点，不可将滴定总量直接解释为铜。"
                )
            elif b == "total":
                refs.update(["P13", "S05", "S06", "S08"])
                work.append(
                    "总硬度　先留取两份等体积独立分样。第一份按 pH 10 情景滴定，测 Ca + Mg 总摩尔量，以 CaCO₃ 计。"
                )
                notes.append(
                    "检查 Fe、Cu、Zn 及络合剂。虚拟硬度通道假设无干扰或已独立分离。缺少回收证据时不能外推至原水。"
                )
            elif b == "ca":
                work.append(
                    "钙与镁　第二份按 pH 12–13 情景滴定，假设镁完全移出。以钙摩尔量从总量扣除，换算 Mg。负差与接近零的差量须复查。"
                )
                check("镁 · 差量可分辨性", c["mg"] > 0.1, "当前差量模型的保守情景下限为 0.1 mg/L。")
            tit = "NaOH" if b == "acid" else "EDTA"
            route += [
                [
                    "A",
                    title,
                    tit + " 滴定",
                    "定量",
                    "分样、空白与标定",
                    "P23 · S03" if b == "acid" else "S04 · S15" if b == "cu_tit" else "S05 · S06",
                ],
                ["B", title, "缩小体积试滴", "半定量候选", "核查体积与误差放大", "设计假设"],
                [
                    "C",
                    title,
                    "酸碱试纸" if b == "acid" else "铜显色分档" if b == "cu_tit" else "硬度色阶",
                    "保留初筛",
                    "仅趋势，不能定量分辨物种",
                    "设计假设",
                ],
            ]
            for r, name in (("sample", "分样"), ("reference", "独立核查"), ("spike", "加标样")):
                if r != "spike" or c["spike"]:
                    manual.append(dict(key=b + "_" + r, label=title + " · " + name))
            volume += c["aliquot"] * (1 + c["spike"])
    volume = round(volume * (c["n"] + 3), 3)
    check(
        "样量",
        volume <= c["sampleMl"],
        f"预计至少 {volume:g} mL 原样，可用 {c['sampleMl']:g} mL。独立验证另备。",
    )
    if manual:
        mode = "按 SOP 人工读数" if c["titMode"] == "manual" else "虚拟滴定仪"
        work.append(
            f"{mode}　每份样品 {c['aliquot']:g} mL。净体积 = 终读 − 初读 − 空白，物质的量 = 标定浓度 × 净体积。配位滴定以游离金属响应模拟指示终点。"
        )
    if ("total" in channels(c) or "cu_tit" in channels(c)) and c["titMode"] == "auto":
        if c["controller"] == "adaptive" and c["estimator"] == "balance":
            work.append(
                "络合终点　用指示体积与 pM 拟合局部物料平衡。缺少双侧数据、系数异常或残差超限时回退到阈值穿越。两种估计及选择依据均保留。"
            )
        else:
            work.append("络合终点　按设定 pM 阈值穿越点做局部线性插值。")
    if c["spike"]:
        additions = []
        if any(k in UV for k in channels(c)):
            additions.append("光谱加 15% 满量程")
        if manual:
            additions.append("滴定加相当于 2.000 mL 名义滴定液的独立标准当量")
        work.append(
            "加标　"
            + "，".join(additions)
            + "。保持最终基质和体积。回收率 =（加标后 − 原样）/ 加入量 × 100%。"
        )
    sequence_index = len(work) + 2  # Two common instructions precede the method.
    work += [
        f"试验顺序　3 次预实验，锁定条件后做 3 个独立模拟参考水平，再做 {c['n']} 次正式重复。每次保留空白和独立核查。",
        f"准入条件　配液偏差 ≤ {c['prepLimit']:g}%，核查与回收偏差 ≤ {c['tolerance']:g}%，RSD ≤ {c['maxRsd']:g}%。光谱另要求 R² ≥ {c['minR2']:g}、空白 ≤ {c['blank']:g} Abs。均为用户可调的研究判据。",
        "复核与归档　任何失控先冻结结果。查核同源分样和母液，另设鉴别实验。将原始曲线、方法快照、例外与来源一并归档。",
    ]
    work.append(
        "选择性检查　另设无目标物的模拟基质，归一化响应应在 ±2% 满量程内。自动滴定附加传感器回测。人工滴定的选择性须另核。"
    )
    if c["actions"]:
        work.append("补充措施　" + "、".join(ACTIONS[a] for a in c["actions"]))
    if c["notes"].strip():
        work.append("人工补充（只作记录）　" + c["notes"].strip())
    if c.get("uvMode") == "manual":
        for b in channels(c):
            if b not in UV:
                continue
            top = UV[b][1]
            work.append(
                f"{LABEL[b]} 人工光度　记录 S0–S5、样品、独立核查、阴性基质与末空白的吸光度和实测峰位。核查液 {top * 0.45:g} mg/L。"
                + (f"加标增量 {top * 0.15:g} mg/L。" if c["spike"] else "")
            )
            for suffix, title, keys in (
                ("low", "S0 / S1 / S2", ["s0", "s1", "s2"]),
                ("high", "S3 / S4 / S5", ["s3", "s4", "s5"]),
                (
                    "read",
                    "样品 / 核查" + (" / 加标" if c["spike"] else ""),
                    ["sample", "reference"] + (["spike"] if c["spike"] else []),
                ),
                ("qc", "阴性 / 峰位 nm / 末空白", ["negative", "peak", "end"]),
            ):
                manual.append(dict(key=b + "_" + suffix, label=LABEL[b] + " · " + title, fields=keys))
    order = {"fast": "CBA", "balanced": "ABC", "precise": "ABC"}[c["goal"]]
    route.sort(key=lambda line: order.index(line[0]))
    steps = [
        "核对样品与分样。区分价态、原色、浑浊和前处理影响。",
        "核对工作液表、批号、有效期与器具。C₁V₁ = C₂V₂。分别移取、定容、混匀、贴签，并独立标定。空白按相同试剂配制，不加分析物。",
    ] + work
    has_uv = any(b in UV for b in channels(c))
    summary = (
        f"本方案针对「{PROFILES[c['profile']]['name']}」采用 {PROFILES[c['profile']]['instruments']} 测定，"
        + ("并保留手机拍照比色初筛。" if has_uv else "含空白、独立核查与平行质控。")
        + "当前参数为模拟情景假设，正式实测前请核对实际样品范围。"
    )
    out = dict(
        routes=route,
        refs=sorted(refs),
        constraints=checks,
        notes=notes,
        sop=steps,
        sequenceIndex=sequence_index,
        rows=rows,
        required=demand,
        manual=manual,
        volume=volume,
        volumeUnit="mL",
        hasColorimetric=has_uv,
        standardizationSpecs=specs_for_rows(c, rows),
        executionModes=execution_modes(c),
        beginnerSummary=summary,
        ok=all(t["ok"] for t in checks),
        origin="SIMULATED",
        version="cp-protocol/3",
    )
    out["beginnerSopGuide"] = sop_guide.build_beginner_sop_guide(c, out, c.get("manualSopGuide"))
    out["precisionEstimate"] = precision_sim.estimate_precision(c, out)
    if c.get("methodNote"):
        out["methodNote"] = c["methodNote"]
    return out
