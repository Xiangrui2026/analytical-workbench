"""Prospective method experiments. Matched synthetic inputs, separate from final validation."""

from __future__ import annotations

import math
import random
import statistics as st

from design_contract import require
from instruments import prepare
from measurement import run
from planner import expected_time
from protocol import LABEL, UNITS, UV, channels, checked, label, plan, truth, unit


def seeds(c, n, purpose="evaluation"):
    require(type(n) is int and 3 <= n <= 20, "方法评价需要 3–20 次平行。")
    return random.Random(f"cp-study/1/{purpose}/{c['seed']}").sample(range(1, 2000000000), n)


def metrics(values, target):
    mean = st.fmean(values)
    sd = st.stdev(values) if len(values) > 1 else None
    return dict(
        n=len(values),
        mean=mean,
        sd=sd,
        rsd=100 * sd / abs(mean) if mean and sd is not None else None,
        bias=100 * (mean / target - 1) if target else None,
        rmse=math.sqrt(st.fmean((v - target) ** 2 for v in values)),
        target=target,
    )


def evaluate(c, streams):
    """Score quantitative chains without ever dropping a failed run from the denominator."""
    d = plan(c)
    errors = [r["detail"] for r in d["constraints"] if not r["ok"]]
    out = dict(
        required=d["required"],
        rows=d["rows"],
        volume=d["volume"],
        errors=errors,
        eligible=False,
        front=False,
        trials=[],
        stats=[],
        attempted=len(streams),
    )
    if errors:
        return out
    observations = {}
    for seed in streams:
        x = c | {"seed": seed}
        prep = prepare(x, "forecast")
        if not prep["ok"]:
            errors.extend(prep["errors"])
            continue
        try:
            trial = run(x, "forecast", 0, prep, retain=False)
        except ValueError as exc:
            errors.append(str(exc))
            continue
        qc = trial["qc"]
        raw = trial["observations"]
        out["trials"].append(
            {
                "seed": seed,
                "time": expected_time(c, trial),
                "observations": raw,
                "ok": trial["ok"],
                "qc": qc,
            }
        )
        errors.extend(v["name"] for v in qc if not v["ok"])
        for item in raw:
            if item["value"] is not None:
                observations.setdefault(item["id"], []).append(item["value"])
            else:
                errors.append(item["name"] + " 缺失结果")
    if observations:
        out["time"] = st.fmean(t["time"] for t in out["trials"])
        out["worst"] = max(abs(v.get("errorPct") or 0) for t in out["trials"] for v in t["observations"])
        for key, values in observations.items():
            m = metrics(values, truth(c, key))
            rec = [
                q["value"]
                for t in out["trials"]
                for q in t["qc"]
                if q["branch"] == key and q["kind"] == "recPct" and q["value"] is not None
            ]
            m.update(
                id=key, name=label(c, key), unit=unit(c, key), recovery=st.fmean(rec) if rec else None
            )
            if len(values) != len(streams) or m["rsd"] is None or m["rsd"] > c["maxRsd"]:
                errors.append(label(c, key) + " 重复性不足")
            out["stats"].append(m)
        if out["worst"] > c["tolerance"]:
            errors.append("最大相对偏差超过设定容差")
    out["errors"] = list(dict.fromkeys(errors))
    out["eligible"] = (
        bool(observations)
        and not errors
        and len(out["trials"]) == len(streams)
        and all(t["ok"] for t in out["trials"])
    )
    return out


def screen(c, streams, method):
    """A deliberately distinct camera/visual simulator. No estimates of instrument validity."""
    out = []
    for b in channels(c):
        if b not in UV:
            continue
        top = UV[b][1] * c["dilution"]
        value = c[b]
        if not top * 0.1 <= value <= top:
            out.append({"name": LABEL[b], "error": "超出合成色阶，转独立确认"})
            continue
        readings = []
        for seed in streams:
            rng = random.Random(f"color/1/{seed}/{b}")

            # Six independently perturbed standards, quantized to 8 bits.
            def signal(x, top=top, rng=rng):
                return max(1, min(254, round(235 * 10 ** (-0.68 * x / top) + rng.gauss(0, 2.1))))

            xs = [top * i / 5 for i in range(6)]
            ys = [signal(x) for x in xs]
            obs = signal(value)
            if method == "visual":
                estimate = xs[min(range(6), key=lambda i: abs(ys[i] - obs))]
            else:

                def transform(y, ys=ys):
                    return math.log10(ys[0] / y) if method == "log" else float(y)

                slope, offset = st.linear_regression(xs, [transform(y) for y in ys])
                estimate = (transform(obs) - offset) / slope
            readings.append(dict(seed=seed, standards=ys, signal=obs, estimate=estimate))
        vals = [r["estimate"] for r in readings]
        if method == "visual":
            row = dict(
                n=len(vals), bandMatch=sum(abs(v - value) <= top / 10 + 1.0e-9 for v in vals) / len(vals)
            )
        else:
            row = metrics(vals, value)
        out.append(row | dict(id=b, name=LABEL[b], unit=UNITS[b], readings=readings))
    return out


def experiment(c, method_ids, n, custom=None):
    require(type(method_ids) is list and 1 <= len(method_ids) <= 12, "至少选择一个方法。")
    streams = seeds(c, n)
    rows = []
    for key in dict.fromkeys(method_ids):
        names = {
            "current": "当前方案",
            "adaptive": "自适应滴定",
            "fixed": "固定步长滴定",
            "continuous": "恒速滴定",
            "raw": "RGB 原始通道",
            "log": "RGB 表观吸光度",
            "visual": "色阶分档",
            "peak": "UV-Vis 峰位对准",
        }
        if key in ("raw", "log", "visual"):
            stats = screen(c, streams, key)
            require(stats, "当前目标不支持显色筛查模型。")
            rows.append(dict(id=key, name=names[key], stats=stats, screen=True))
            continue
        if key in ("copper", "copper_tit"):
            require(c["profile"] in ("copper", "copper_tit"), "铜的方法只能用于同一模拟铜样品。")
            patch = {"profile": key}
            names[key] = "铜 · UV-Vis 光度法" if key == "copper" else "分离铜 · EDTA 滴定"
        elif key in ("fixed", "adaptive", "continuous"):
            require(any(b not in UV for b in channels(c)), "当前任务不含滴定通道。")
            patch = {"controller": key, "estimator": "balance" if key == "adaptive" else "crossing"}
        elif key == "peak":
            patch = {"wl" + b.title(): UV[b][0] for b in channels(c) if b in UV}
            require(patch, "当前任务不含光度通道。")
        elif key == "current":
            patch = {}
        elif custom and key in custom:
            patch = custom[key]["parameters"]
            names[key] = custom[key]["name"]
        else:
            raise ValueError("未知评价方法。")
        row = evaluate(
            checked(c | patch | {"titMode": "auto", "prepMode": "auto", "uvMode": "auto"}), streams
        )
        rows.append(row | dict(id=key, name=names[key], patch=patch, screen=False))
    return dict(rows=rows, seeds=streams, version="cp-study/1", origin="SIMULATED", n=n)
