"""Signal-level numerical experiments. No claim to simulate speciation or peak separation."""

from __future__ import annotations

import math

import assays as a
from assay_plan import ROLES
from optics import fit
from sample_path import processed, transfer
from simulation import fault, noise_scale, stream
from titration import manual_titration


def challenge(c, i):
    level = {}
    for b, t in a.targets(c).items():
        if t["kind"] == "curve":
            level[b] = t["top"] * c["dilution"] * (0.16, 0.39, 0.72)[i]
        else:
            level[b] = a.per_ml(c, t) * (3.5, 7.1, 12.8)[i]
    return c | level


def influence(c, stage, flag):
    return fault(c, stage, flag) and flag not in c["actions"]


def transformed(c, stage, v, span, process):
    v = processed(v, span, process)
    if influence(c, stage, "matrix"):
        v *= 0.83
    if influence(c, stage, "interferent") or fault(c, stage, "unknown"):
        v += span * 0.06
    return v


def titre(c, t, b, stage, i, prepared, manual, process, check):
    row = prepared["naoh"]
    factor = a.per_ml(c, t)
    actual = row["calculated"] * (1.12 if influence(c, stage, "stock") else 1)
    rng = stream(c, stage, i, b + ".titrate")
    error = noise_scale(c)
    raw = []
    for role, level in (("sample", c[b]), ("reference", factor * 8), ("spike", c[b] + factor * 2))[
        : 2 + int(c["spike"])
    ]:
        if manual is not None:
            raw.append(manual_titration(manual, b + "_" + role))
            continue
        if role != "reference":
            level = transformed(c, stage, level, 20 * factor, process)
        blank = 0.006 + abs(rng.gauss(0, 0.0004 * error))
        volume = level / factor * c["titrant"] / actual + blank + rng.gauss(0, 0.0015 * error)
        if influence(c, stage, "lag") or influence(c, stage, "drift"):
            volume += 0.65
        if volume > 20 or volume <= blank:
            raise ValueError(t["name"] + " 超出滴定管容量或空白无效。")
        raw.append(
            dict(
                role=role,
                origin="SIMULATED",
                initial=0,
                final=volume,
                blank=blank,
                net=volume - blank,
                trace=[],
                columns=[],
            )
        )
    negative = None
    if manual is None:
        negative = transformed(c, stage, 0, 20 * factor, process) * 100 / (20 * factor) + rng.gauss(
            0, 0.01 * error
        )
        check(b, "negative", "阴性基质响应 / % FS", negative, "± 2", abs(negative) <= 2)
    values = [v["net"] * factor * row["use"] / c["titrant"] for v in raw]
    blank = max(x["blank"] for x in raw)
    check(b, "blank", "空白 / mL", blank, "≤ 0.05", blank <= 0.05)
    net = raw[0]["net"]
    check(b, "range", "净耗 / mL", net, "0.5–19", 0.5 <= net <= 19)
    return dict(
        name=t["name"],
        kind="titration",
        raw=raw,
        endpoint=t["endpoint"],
        negativeMatrixPct=negative,
        value=values[0],
        equivalent=t["equivalent"],
        refPct=values[1] * 100 / (factor * 8),
        blank=blank,
        recPct=(values[2] - values[0]) * 100 / (factor * 2) if c["spike"] else None,
        seconds=sum(10 + 5 * r["net"] for r in raw),
    )


def read_fields(manual, prefix, spike):
    try:
        values = {}
        for suffix, fields in (
            ("low", ["s0", "s1", "s2"]),
            ("high", ["s3", "s4", "s5"]),
            ("read", [k for k, _ in ROLES[: 2 + int(spike)]]),
            ("qc", ["negative", "end"]),
        ):
            for name in fields:
                v = float(manual[prefix + suffix][name])
                if not math.isfinite(v) or abs(v) > 1e12:
                    raise ValueError
                values[name] = v
        return values
    except (ValueError, TypeError, KeyError, OverflowError):
        raise ValueError("外标读数缺失或无效。请填写各组分的原始响应。") from None


def curves(c, t, b, stage, i, prepared, manual, process, check):
    components = []
    scale = noise_scale(c)
    use = [0] + [prepared[f"{b}s{j}"]["use"] / 100 for j in range(1, 6)]
    actual = [0] + [prepared[f"{b}s{j}"]["calculated"] / 100 for j in range(1, 6)]
    for j, (part, fraction) in enumerate(a.fractions(t).items()):
        top = t["top"] * fraction
        if manual is not None:
            values = read_fields(manual, f"{b}_{j}_", c["spike"])
        else:
            rng = stream(c, stage, i, f"{b}.{j}.external")
            response = 0.6 + (j % 8) * 0.07

            def signal(f, rng=rng, response=response):
                return 0.001 + response * f + rng.gauss(0, 0.0001 * scale)

            stock = 1.12 if influence(c, stage, "stock") else 1
            values = {f"s{k}": signal(v * stock) for k, v in enumerate(actual)}
            x = c[b] / c["dilution"] * fraction / top
            values.update(
                reference=signal(0.45),
                negative=signal(0.09 if influence(c, stage, "interferent") else 0),
                end=signal(0.08 if influence(c, stage, "drift") else 0),
            )
            for role, level in (("sample", x), ("spike", x + 0.15))[: 1 + int(c["spike"])]:
                values[role] = signal(
                    transformed(c, stage, level, 1, process) * (0.8 if influence(c, stage, "lag") else 1)
                )
        points = [[u, values[f"s{k}"]] for k, u in enumerate(use)]
        slope, offset, r2, _ = fit(points)

        def inverse(name, v=values, m=slope, q=offset):
            return (v[name] - q) / m

        obs = inverse("sample")
        if stage in ("verify", "forecast"):
            assigned = c[b] * fraction
            delta = (obs * top * c["dilution"] / assigned - 1) * 100
            check(
                b,
                "assigned",
                part + " · 分项偏差 / %",
                delta,
                f"± {c['tolerance']:g}",
                abs(delta) <= c["tolerance"],
            )
        components.append(
            dict(
                name=part,
                top=top,
                points=[[u * top, y] for u, y in points],
                signals=values,
                slope=slope / top,
                intercept=offset,
                r2=r2,
                relative=obs,
                value=obs * top * c["dilution"],
                refPct=inverse("reference") * 100 / 0.45,
                recPct=(inverse("spike") - obs) * 100 / 0.15 if c["spike"] else None,
                upper=inverse("spike") if c["spike"] else obs,
                negative=abs(inverse("negative")) * 100,
                blank=max(abs(values[k] / slope) for k in ("s0", "end")) * 100,
            )
        )

    def worst(field, center=0):
        return max((r[field] for r in components), key=lambda v: abs(v - center))

    r2 = min(x["r2"] for x in components)
    low = min(x["relative"] for x in components)
    high = max(x["upper"] for x in components)
    check(b, "curve", "最低校准 R²", r2, f"≥ {c['minR2']:g}", r2 >= c["minR2"])
    check(b, "range", "最低样品 / % FS", low * 100, "≥ 10", low >= 0.1)
    check(b, "range", "最高含加标 / % FS", high * 100, "≤ 100", high <= 1)
    check(b, "blank", "最大空白 / % FS", worst("blank"), "≤ 1", worst("blank") <= 1)
    check(b, "negative", "阴性最大响应 / % FS", worst("negative"), "≤ 2", worst("negative") <= 2)
    return dict(
        name=t["name"],
        kind="curve",
        components=components,
        value=sum(r["value"] for r in components),
        unit=t["unit"],
        refPct=worst("refPct", 100),
        recPct=worst("recPct", 100) if c["spike"] else None,
        seconds=(9 + int(c["spike"])) * (60 if len(components) > 1 else 4) + c["dilution"] * 0.04,
    )


def observe(c, stage, index, prep, manual, check, emit):
    hand = stage != "forecast" and (c["titMode"] == "manual" or c.get("uvMode") == "manual")
    if hand != (manual is not None):
        raise ValueError("应按本次选择的执行方式提交完整读数，不能混用模拟数据。")
    raw = {}
    traces = []
    prepared = {r["key"]: r for r in prep["rows"]}
    for b, t in a.targets(c).items():
        process = None if hand else transfer(c, stage, index, b)
        observe_one = curves if t["kind"] == "curve" else titre
        record = observe_one(c, t, b, stage, index, prepared, manual, process, check)
        if process:
            record["processing"] = process
            blank = process["blankFraction"] * 100
            check(b, "processBlank", "过程空白 / % FS", blank, "≤ 0.2", blank <= 0.2)
        if t["kind"] == "curve":
            for j, item in enumerate(record["components"]):
                traces.append(
                    dict(
                        name=item["name"] + " · 外标",
                        x="浓度 / " + t["unit"],
                        y="响应",
                        source=b,
                        type="component",
                        component=j,
                    )
                )
        for field, title in (("refPct", "独立核查"), ("recPct", "加标回收")):
            v = record[field]
            if v is not None:
                check(
                    b,
                    field,
                    title + "（最差项） / %",
                    v,
                    f"100 ± {c['tolerance']:g}",
                    abs(v - 100) <= c["tolerance"],
                )
        raw[b] = record
        emit(b, record["value"])
    return raw, traces
