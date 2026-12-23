"""Measurement chain, independent controls, repeatability and guard decisions."""

from __future__ import annotations

from decimal import Decimal, ROUND_HALF_EVEN
from math import floor, isfinite, log10, sqrt
from statistics import fmean, stdev

import assay_readings
import assays
import drivers
from instruments import fault, manual_titration, noise_scale, optics, prepare, stream, titrate
from optics import manual_optics
from protocol import (
    CA,
    CACO3,
    CU,
    LABEL,
    MG,
    TIT,
    UV,
    channels,
    execution_modes,
    plan,
    truth,
    unit,
)
from protocol import label as channel_name
from sample_path import processed, transfer


def challenge(c, stage, index):
    """Assigned synthetic samples, independent of calibration points.

    Values are held out from the controller and used after reconstruction for scoring.
    """
    if stage != "verify":
        return c
    if c["profile"] == assays.PROFILE:
        return assay_readings.challenge(c, index)
    frac = (0.16, 0.39, 0.72)[index]
    v = (3.5, 7.1, 12.8)[index] / c["aliquot"]
    return c | dict(
        fe=80 * frac * c["dilution"],
        cu=v * c["cuEdta"] * CU if c["profile"] == "copper_tit" else 4 * frac * c["dilution"],
        acid=v * c["titrant"],
        ca=0.62 * v * c["edta"] * CA,
        mg=0.38 * v * c["edta"] * MG,
    )


def titration_panel(c, stage, idx, b, prep, manual, retain, process=None):
    typ = "naoh" if b == "acid" else "edta"
    row = next(r for r in prep["rows"] if r["key"] == typ)
    nominal = row["target"]
    use = row["use"]
    actual = row["calculated"] if row["origin"] == "SIMULATED" else use
    if fault(c, stage, "stock"):
        actual *= 1.001 if "stock" in c["actions"] else 1.12
    equivalent = {"total": CACO3, "acid": 1.0, "ca": CA, "cu_tit": CU}[b]
    molar = truth(c, b) / equivalent
    frac = (c["ca"] / CA) / molar if b == "total" and molar else 1.0
    std = nominal * 8 / c["aliquot"]
    add = nominal * 2 / c["aliquot"]

    def observation(role, level):
        if manual is not None:
            return manual_titration(manual, b + "_" + role)
        if role != "reference":
            level = processed(level, nominal * 20 / c["aliquot"], process)
            if fault(c, stage, "matrix"):
                level *= 0.995 if "matrix" in c["actions"] else 0.83
            if fault(c, stage, "interferent") or fault(c, stage, "unknown"):
                level += (
                    nominal
                    / c["aliquot"]
                    * (0.01 if "interferent" in c["actions"] and not fault(c, stage, "unknown") else 1.0)
                )
        return titrate(
            c,
            stage,
            idx,
            b,
            role,
            level,
            frac if role != "reference" else (0.67 if b == "total" else 1.0),
            actual,
            retain,
        )

    raw = [observation("sample", molar), observation("reference", std)]
    if c["spike"]:
        raw.append(observation("spike", molar + add))

    def calc(x):
        return x["net"] * use / c["aliquot"] if x["net"] is not None else None

    out = [calc(x) for x in raw]
    if None in out:
        return dict(value=None, raw=raw, reason="达到 20 mL 时未识别可靠终点。")
    return dict(
        value=out[0] * equivalent,
        raw=raw,
        refPct=out[1] * 100 / std,
        recPct=(out[2] - out[0]) * 100 / add if c["spike"] else None,
        blank=max(r["blank"] for r in raw),
    )


def run(c, stage, index, prep, manual=None, retain=True):
    if not prep or not prep["ok"]:
        raise ValueError("先完成配液并确认标定值。")
    if stage not in ("forecast", "pre", "verify", "batch"):
        raise ValueError("无效的试验阶段。")
    if not 0 <= index < (c["n"] if stage == "batch" else 3):
        raise ValueError("重复序号无效。")
    if (
        stage != "forecast"
        and c["titMode"] == "manual"
        and any(b in TIT for b in channels(c))
        and manual is None
    ):
        raise ValueError("人工滴定需录入当前重复的全部读数。")
    hand_uv = stage != "forecast" and c.get("uvMode") == "manual"
    if hand_uv and any(k in UV for k in channels(c)) and not manual:
        raise ValueError("需录入各通道的标准、样品和光度质控读数。")
    level = challenge(c, stage, index)
    observations, raw, qc = [], {}, []

    def check(b, kind, label, value, criterion, ok):
        qc.append(
            dict(
                branch=b,
                kind=kind,
                name=channel_name(c, b) + " · " + label,
                value=value,
                criterion=criterion,
                ok=bool(ok),
            )
        )

    def emit(b, value):
        item = dict(id=b, name=channel_name(c, b), value=value, unit=unit(c, b))
        if stage in ("verify", "forecast"):
            target = truth(level, b)
            item["assigned"] = target
            if value is not None and target:
                item["errorPct"] = (value - target) / target * 100
                if stage == "verify":
                    check(
                        b,
                        "assigned",
                        "留出水平偏差 / %",
                        item["errorPct"],
                        f"± {c['tolerance']:g}",
                        abs(item["errorPct"]) <= c["tolerance"],
                    )
        observations.append(item)

    composed = c["profile"] == assays.PROFILE
    if composed:
        raw, traces = assay_readings.observe(level, stage, index, prep, manual, check, emit)
    for b in () if composed else channels(c):
        process = transfer(c, stage, index, b) if (not hand_uv if b in UV else manual is None) else None
        if b in UV:
            data = (
                manual_optics(c, b, prep, manual)
                if hand_uv
                else optics(c, stage, index, b, level[b], prep, retain, process)
            )
            check(b, "curve", "校准 R²", data["r2"], f"≥ {c['minR2']:g}", data["r2"] >= c["minR2"])
            check(
                b, "blank", "空白 / Abs", data["blank"], f"≤ {c['blank']:g}", data["blank"] <= c["blank"]
            )
            x = data["value"] / c["dilution"]
            check(
                b,
                "range",
                "反算 / mg/L",
                x,
                f"{data['low']:.3f}–{data['high']:.3f}",
                data["low"] <= x <= data["high"],
            )
            offset = data["observedPeak"] - UV[b][0]
            check(b, "peak", "峰位偏移 / nm", offset, "± 6", abs(offset) <= 6)
        else:
            data = titration_panel(level, stage, index, b, prep, manual, retain, process)
            check(b, "end", "已读取终点", int(data["value"] is not None), "1", data["value"] is not None)
            if data["value"] is not None:
                check(b, "blank", "空白 / mL", data["blank"], "≤ 0.05", data["blank"] <= 0.05)
                check(
                    b,
                    "range",
                    "净耗 / mL",
                    data["raw"][0]["net"],
                    "0.5–19",
                    0.5 <= data["raw"][0]["net"] <= 19,
                )
        # Matched target-free negative matrix (not the reagent blank).
        # User-chosen stress cases may be unrepresented in the matrix witness.
        witness = stream(c, stage, index, b + ".witness")
        uv = b in UV
        synthetic = (not hand_uv) if uv else manual is None
        if uv and hand_uv:
            negative = data["negativeMatrixPct"]
            check(b, "negative", "阴性基质响应 / % FS", negative, "± 2", abs(negative) <= 2)
        if synthetic:
            scale = noise_scale(c)
            cross = witness.gauss(0, 0.12 * scale)
            if fault(c, stage, "interferent"):
                cross += 0.2 if "interferent" in c["actions"] else 10.0
            data["negativeMatrixPct"] = cross
            check(b, "negative", "阴性基质响应 / % FS", cross, "± 2", abs(cross) <= 2)
            if not uv:
                drift = witness.gauss(0, 0.001 * scale)
                if fault(c, stage, "drift"):
                    drift += 0.008 if "drift" in c["actions"] else 0.7
                data["sensorReturn"] = drift
                check(b, "return", "回测偏移", drift, "± 0.02", abs(drift) <= 0.02)
        if process:
            data["processing"] = process
            blank = process["blankFraction"] * 100
            check(b, "processBlank", "过程空白 / % FS", blank, "≤ 0.2", blank <= 0.2)
        raw[b] = data
        if data["value"] is not None:
            for field, name in [("refPct", "独立核查 / %"), ("recPct", "加标回收 / %")]:
                r = data.get(field)
                if r is not None:
                    check(b, field, name, r, f"100 ± {c['tolerance']:g}", abs(r - 100) <= c["tolerance"])
        emit(b, data["value"])
    if "total" in raw:
        total, ca = raw["total"]["value"], raw["ca"]["value"]
        value = (total / CACO3 - ca / CA) * MG if total is not None and ca is not None else None
        emit("mg", value)
        check("mg", "difference", "差量 / mg/L", value, "> 0.1", value is not None and value > 0.1)
    if not composed:
        traces = []
    for b, data in () if composed else raw.items():
        if b in UV:
            if data.get("scan"):
                traces.append(
                    dict(
                        name=LABEL[b] + " · 吸收光谱",
                        x="波长 / nm",
                        y="吸光度 / Abs",
                        source=b,
                        type="scan",
                    )
                )
            traces.append(
                dict(
                    name=LABEL[b] + " · 工作曲线",
                    x="浓度 / mg/L",
                    y="吸光度 / Abs",
                    source=b,
                    type="points",
                )
            )
        elif data["raw"][0]["trace"]:
            traces.append(
                dict(
                    name=LABEL[b] + " · 滴定",
                    x="加液体积 / mL",
                    y="pH" if b == "acid" else "游离金属响应 / pM",
                    source=b,
                    type="trace",
                )
            )
    return dict(
        origin="SIMULATED" if manual is None and prep["source"] == "SIMULATED" else "MIXED_UNVERIFIED",
        executionModes=execution_modes(c),
        stage=stage,
        index=index,
        observations=observations,
        **({"manualInput": manual} if manual is not None else {}),
        raw=raw,
        qc=qc,
        traces=traces,
        ok=all(r["ok"] for r in qc),
        seed=c["seed"],
        version="cp-lab/3",
    )


def round_half_even_sig(value: float, sig_figs: int) -> str:
    """Format a finite value to `sig_figs` significant figures via GB/T 8170 round-half-to-even."""
    if not isfinite(value):
        return "—"
    sf = max(1, int(sig_figs))
    if value == 0:
        return f"0.{'0' * (sf - 1)}" if sf > 1 else "0"
    exp = floor(log10(abs(value)))
    decimals = sf - 1 - exp
    quant = Decimal(1).scaleb(-decimals)
    q = Decimal(str(value)).quantize(quant, rounding=ROUND_HALF_EVEN)
    return format(q, f".{max(0, decimals)}f") if decimals >= 0 else format(q, "f")


def _sig_fig_report(c, branch, mean, sd, u):
    """Derive effective significant figures from the active instrument driver and align with uncertainty."""
    is_uv = branch in UV or (
        c.get("profile") == assays.PROFILE
        and any(a.get("id") == branch and a.get("kind") == "curve" for a in c.get("assays", []))
    )
    kind = "uvvis" if is_uv else "titrator"
    drv_id = c.get("uvVisDriver" if is_uv else "titratorDriver")
    try:
        met = drivers.driver_metrology(kind, drv_id)
    except Exception:
        met = {"driverId": drv_id or kind, "sigFigs": 3 if is_uv else 4, "resolution": 0.0001 if is_uv else 0.001, "resolutionUnit": "AU" if is_uv else "mL"}
    sf = int(met.get("sigFigs", 4))
    source = f"{met['driverId']} ({met['resolution']} {met['resolutionUnit']} → {sf} 位有效数字)"
    if not is_uv and c.get("titMode") == "manual":
        sf = min(sf, 4)
        source += " · 手动滴定管 (0.01 mL)"
    if any(float(c.get(k) or 0) > 0 for k in ("sampleMassG",)) or (
        c.get("profile") == assays.PROFILE and any(a.get("sampleState") == "solid" for a in c.get("assays", []))
    ):
        sf = min(sf, 4)
        source += " · 分析天平 (0.0001 g)"

    # Uncertainty decimal alignment (GB/T 8170 / Eurachem): 2 sig figs if leading digit is 1 or 2, else 1.
    reported_u = None
    reported_mean = round_half_even_sig(mean, sf)
    if u is not None and isfinite(u) and u > 0 and isfinite(mean):
        u_exp = floor(log10(abs(u)))
        lead = int(abs(u) / (10 ** u_exp))
        u_sf = 2 if lead in (1, 2) else 1
        u_dec = max(0, u_sf - 1 - u_exp)
        reported_u = round_half_even_sig(u, u_sf)
        mean_exp = floor(log10(abs(mean))) if abs(mean) > 0 else 0
        max_mean_dec = max(0, sf - 1 - mean_exp)
        aligned_dec = min(u_dec, max_mean_dec)
        q_mean = Decimal(str(mean)).quantize(Decimal(1).scaleb(-aligned_dec), rounding=ROUND_HALF_EVEN)
        reported_mean = format(q_mean, f".{aligned_dec}f")
    reported_sd = round_half_even_sig(sd, 2) if (sd is not None and isfinite(sd) and sd > 0) else None
    return dict(
        sigFigs=sf,
        sigFigSource=source,
        roundingRule="GB/T 8170 四舍六入五成双",
        reportedMean=reported_mean,
        reportedSd=reported_sd,
        reportedU=reported_u,
    )


def summarize(c, runs):
    if not runs:
        raise ValueError("缺少读数。")
    stage = runs[0]["stage"]
    if any(r["index"] != i or r["stage"] != stage for i, r in enumerate(runs)):
        raise ValueError("重复或不连续的试验记录。")
    stats, failed, qc = [], [], []
    for r in runs:
        for q in r["qc"]:
            if not q["ok"]:
                failed.append(q["name"])
    n = len(runs)
    for b in list(channels(c)) + (["mg"] if "total" in channels(c) else []):
        items = [next(o for o in r["observations"] if o["id"] == b) for r in runs]
        series = [o["value"] for o in items]
        common = dict(id=b, name=channel_name(c, b), unit=unit(c, b), n=n)
        if None in series:
            stats.append(
                common | dict(mean=None, qual="无法判定", band="缺失", decision="复核", series=series)
            )
            continue
        if stage == "verify":
            errors = [o["errorPct"] for o in items]
            stats.append(
                common | dict(mean=None, series=series, maxBias=max(map(abs, errors)), errors=errors)
            )
            continue
        mean = fmean(series)
        sd = stdev(series) if n > 1 else None
        rsd = 100 * sd / abs(mean) if n > 1 and abs(mean) > 1e-12 else None
        if n > 1:
            q = dict(
                branch=b,
                kind="rsd",
                name=channel_name(c, b) + " · 平行 RSD / %",
                value=rsd,
                criterion=f"≤ {c['maxRsd']:g}",
                ok=rsd is not None and rsd <= c["maxRsd"],
            )
            qc.append(q)
            if not q["ok"]:
                failed.append(q["name"])
        # Type A on paired differences retains covariance. Scenario Type B is
        # shared across repeats and never divided by sqrt(n).
        rel_shared = {"ideal": 0, "precision": 0.001, "stress": 0.005}[c["scenario"]]
        u = sqrt((sd or 0) ** 2 / n + (mean * rel_shared) ** 2) if n > 1 else None
        high = c["threshold"] if c["profile"] != assays.PROFILE and b == channels(c)[0] else None
        guard = max(c["guard"], 2 * u if u is not None else 0.0)
        decision = "未设阈值"
        if high is not None:
            decision = (
                "临界复核" if abs(mean - high) <= guard else ("高侧确认" if mean >= high else "低侧")
            )
        if b in UV:
            bounds = [UV[b][1] * x * c["dilution"] for x in (0.1, 0.25, 0.5, 0.75, 1.0)]
        else:
            bounds = [
                0.0,
                0.5,
                1.0,
                2.0,
                4.0,
                8.0,
                16.0,
                32.0,
                64.0,
                128.0,
                256.0,
                512.0,
                1024.0,
                2048.0,
            ]
        band = next(
            (f"[{lo:g}, {hi:g})" for lo, hi in zip(bounds, bounds[1:], strict=False) if lo <= mean < hi),
            "区间边界",
        )
        stopped = any(
            not q["ok"] and (q["branch"] == b or b == "mg" and q["branch"] in ("ca", "total"))
            for r in runs
            for q in r["qc"]
        )
        stopped = stopped or (n > 1 and (rsd is None or rsd > c["maxRsd"]))
        qual = "支持响应" if mean > 0 else "未见正响应"
        if stopped:
            qual, band, decision = "无法判定", "—", "质控复核"
        stats.append(
            common
            | dict(
                mean=mean, sd=sd, rsd=rsd, u=u, series=series, qual=qual, band=band, decision=decision
            )
            # A forecast always uses the simulator, even when the operator
            # selects a manual burette later. Replays must use its metrology.
            | _sig_fig_report(c | {"titMode": "auto"} if stage == "forecast" else c, b, mean, sd, u)
        )
    cov = None
    if "total" in channels(c) and n > 1 and stage != "verify":
        a, b = [next(t["series"] for t in stats if t["id"] == x) for x in ("total", "ca")]
        if None not in a + b:
            cov = (
                sum((x - fmean(a)) * (y - fmean(b)) for x, y in zip(a, b, strict=True))
                / (n - 1)
                / CACO3
                / CA
            )
    return dict(
        stage=stage,
        ok=not failed and all(r["ok"] for r in runs),
        stats=stats,
        qc=qc,
        failures=list(dict.fromkeys(failed)),
        n=n,
        covariance=cov,
    )


def campaign(c, stage, prep, manuals=None):
    if not plan(c)["ok"]:
        raise ValueError("请先处理方案中的硬约束。")
    if stage not in ("pre", "verify", "forecast"):
        raise ValueError("仅支持模拟、预实验与独立验证。")
    count = 1 if stage == "forecast" else 3
    if stage == "forecast":
        prep = prepare(c, stage)
    if manuals is not None and len(manuals) != count:
        raise ValueError("需按每次平行试验填写读数。")
    runs = [run(c, stage, i, prep, manuals[i] if manuals else None) for i in range(count)]
    return dict(runs=runs, summary=summarize(c, runs))
