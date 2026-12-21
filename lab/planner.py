"""Bounded multi-objective comparison, separate from the approved batch path.

The scoring targets are synthetic user estimates. We compare candidates using
paired, independent development streams. No verification or future batch data
enter the rankings; all decision thresholds and user-chosen repeats are fixed.
"""

from __future__ import annotations

import math
import random
import statistics

from instruments import prepare
from measurement import run
from protocol import TIT, UV, channels, checked, plan, truth

PARAMETERS = ("aliquot", "dilution", "wlFe", "wlCu", "path", "step", "controller", "mixSec", "estimator")
LABELS = {
    "aliquot": "分样 mL",
    "dilution": "光度稀释倍数",
    "wlFe": "铁波长 nm",
    "wlCu": "铜波长 nm",
    "path": "光程 mm",
    "step": "最大步长 mL",
    "controller": "控制",
    "mixSec": "等待 s",
    "estimator": "终点",
}
NAMES = {
    "adaptive": "自适应",
    "threshold": "阈值减速",
    "continuous": "恒速",
    "fixed": "固定步长",
    "balance": "局部平衡",
    "crossing": "穿越",
}
PROFILE_NAMES = (
    "当前条件",
    "对准峰位与量程",
    "节约原样",
    "平衡耗时",
    "缩短等待",
    "增加信号",
    "小步稳定",
)


def settings(c):
    uv = [b for b in channels(c) if b in UV]
    tit = [b for b in channels(c) if b in TIT]
    # Keep a common dilution across optical branches. An impossible overlap
    # remains visible as a rejected candidate.
    upper = 0.85 if c["spike"] else 1
    factor = max([1.0] + [c[b] / (UV[b][1] * upper * 0.9) for b in uv])
    dilution = max(1.0, min(50.0, math.ceil(factor * 100) / 100))
    max_dilution = min([50.0] + [c[b] / (UV[b][1] * 0.13) for b in uv])
    tuned = {}
    if uv:
        tuned.update({"wl" + b.title(): UV[b][0] for b in uv})
        tuned.update(path=10, dilution=dilution)
    if tit:
        tuned.update(controller="adaptive", estimator="balance", step=0.1)
    max_aliquot = c["sampleMl"] / (c["n"] + 3) / (1 + c["spike"]) / max(1, len(tit))
    candidates = [{}, tuned]
    for ratio, light, wait, step in [
        (0.5, 12, 1.8, 0.1),
        (1, 12, 1.3, 0.1),
        (1, 10, 0.85, 0.18),
        (1.2, 16, 2.2, 0.08),
        (1, 15, 2.5, 0.04),
    ]:
        trial = tuned | {"mixSec": wait}
        if uv:
            trial["path"] = light
            if ratio < 1:
                trial["dilution"] = round(max(1.0, min(2 * dilution, max_dilution)), 2)
        if tit:
            trial["step"] = step
            trial["aliquot"] = round(max(1.0, min(50.0, c["aliquot"] * ratio, max_aliquot * 0.92)), 3)
        candidates.append(trial)
    seen = set()
    for name, patch in zip(PROFILE_NAMES, candidates, strict=True):
        diff = {k: v for k, v in patch.items() if c[k] != v}
        key = tuple(sorted(diff.items()))
        if key in seen:
            continue
        seen.add(key)
        describe = "  ·  ".join(LABELS[k] + " " + str(NAMES.get(v, v)) for k, v in diff.items())
        yield name, diff, describe or "保留任务中的当前设定"


def expected_time(c, observed):
    # Serialized virtual schedule. No claim about manual labor or a real robot.
    seconds = 0.0
    for key, channel in observed["raw"].items():
        if "seconds" in channel:
            seconds += channel["seconds"]
            continue
        if key in UV:
            mixing = 8 * c["mixSec"]
            if "lag" in c["actions"]:
                mixing = max(180, mixing)
            seconds += mixing + len(channel["points"]) + 3 + int(c["spike"]) + 201 * 0.05
        else:
            seconds += sum(trace["seconds"] for trace in channel["raw"])
    return seconds


def score(c, seeds):
    design = plan(c)
    summary = {
        "volume": design["volume"],
        "errors": [q["detail"] for q in design["constraints"] if not q["ok"]],
        "required": design["required"],
        "rows": design["rows"],
        "eligible": False,
        "front": False,
    }
    if not design["ok"]:
        return summary
    trials = []
    for seed in seeds:
        candidate = c | {"seed": seed}
        prep = prepare(candidate, "forecast")
        if not prep["ok"]:
            summary["errors"].extend(prep["errors"])
            continue
        try:
            obs = run(candidate, "forecast", 0, prep, retain=False)
        except ValueError as error:
            summary["errors"].append(str(error))
            continue
        errors = []
        for item in obs["observations"]:
            goal = truth(candidate, item["id"])
            if item["value"] is not None and goal > 0:
                errors.append(100 * abs(item["value"] / goal - 1))
        if not obs["ok"] or len(errors) != len(obs["observations"]):
            summary["errors"].extend(item["name"] for item in obs["qc"] if not item["ok"])
            continue
        trials.append({"seed": seed, "maxRelativeError": max(errors), "time": expected_time(c, obs)})
    summary["trials"] = trials
    summary["errors"] = list(dict.fromkeys(summary["errors"]))
    if trials:
        summary["time"] = statistics.fmean(t["time"] for t in trials)
        summary["worst"] = max(t["maxRelativeError"] for t in trials)
        if summary["worst"] > c["tolerance"]:
            summary["errors"].append("情景偏差超过设定容差")
    summary["eligible"] = len(trials) == len(seeds) and not summary["errors"]
    return summary


def dominates(a, b):
    keys = ("time", "volume", "worst")
    return all(a[k] <= b[k] for k in keys) and any(a[k] < b[k] for k in keys)


def rank(rows, goal):
    acceptable = [r for r in rows if r["eligible"]]
    front = [r for r in acceptable if not any(dominates(other, r) for other in acceptable)]
    if not front:
        return -1
    for row in front:
        row["front"] = True
    if goal == "fast":
        preferred = min(front, key=lambda r: (r["time"], r["volume"], r["worst"]))
    elif goal == "precise":
        preferred = min(front, key=lambda r: (r["worst"], r["time"], r["volume"]))
    else:
        axes = ("time", "volume", "worst")
        low = {k: min(r[k] for r in front) for k in axes}
        span = {k: max(r[k] for r in front) - low[k] for k in axes}

        def regret(r):
            return max((r[k] - low[k]) / (span[k] or 1.0) for k in axes)

        preferred = min(front, key=lambda r: (regret(r), r["worst"]))
    return rows.index(preferred)


def compare(c, draws=6):
    if not isinstance(draws, int) or not 3 <= draws <= 24:
        raise ValueError("情景次数范围为 3–24。")
    stream = random.Random(f"cp-compare/1/{c['seed']}")
    seeds = stream.sample(range(1, 2000000000), draws)
    records = []
    for name, patch, description in settings(c):
        row = score(checked(c | patch), seeds)
        row.update(name=name, patch=patch, detail=description)
        records.append(row)
    preferred = rank(records, c["goal"])
    return dict(
        records=records,
        preferred=preferred,
        draws=draws,
        seeds=seeds,
        goal=c["goal"],
        version="cp-compare/1",
        origin="SIMULATED",
    )
