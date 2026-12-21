"""Paired end-to-end synthetic campaign benchmark, cp-bench/1.

Independent projects are the unit, never pixels, technical replicates or channels.
Scoring has access to latent concentrations. Controllers and the experiment
selection policy do not. Results measure this simulator only.
"""

from __future__ import annotations

import random
from math import exp, lgamma, log, log1p

from instruments import prepare
from measurement import campaign, run
from protocol import BRANCHES, checked, plan, truth
from review import diagnose

POLICIES = {
    "direct": "直接采用读数",
    "hold": "固定质控 · 异常即停",
    "fixed": "固定排查 + 验证",
    "adaptive": "按信息增益排查 + 验证",
    "ablation": "信息增益 · 去掉独立验证",
}
FAULTS = ("none", "stock", "matrix", "lag", "drift", "interferent", "unknown")
SPLITS = ("calibration", "test", "shift")


def upper(k, n, alpha=0.05):
    """Exact one-sided Clopper-Pearson upper endpoint via binomial CDF inversion."""
    if not (0 <= k <= n and n > 0 and 0 < alpha < 1):
        raise ValueError("二项界参数无效")
    if k == 0:
        return 1 - alpha ** (1 / n)
    if k == n:
        return 1.0
    lo, hi = k / n, 1.0
    coeff = [lgamma(n + 1) - lgamma(j + 1) - lgamma(n - j + 1) for j in range(k + 1)]
    for _ in range(54):
        p = (lo + hi) / 2
        cdf = sum(exp(a + j * log(p) + (n - j) * log1p(-p)) for j, a in enumerate(coeff))
        if cdf > alpha:
            lo = p
        else:
            hi = p
    return hi


def generate(seed, split, i, budget):
    rng = random.Random(f"cp-bench/1/{seed}/{split}/{i}")
    profile = rng.choice(tuple(BRANCHES))
    injected = rng.choice(FAULTS)
    shifted = split == "shift"
    c = checked(
        dict(
            profile=profile,
            seed=rng.randrange(1, 1900000000),
            budget=budget,
            n=1,
            fe=rng.uniform(15, 52),
            cu=rng.uniform(0.65, 2.9),
            ca=rng.uniform(28, 73),
            mg=rng.uniform(6, 28),
            acid=rng.uniform(15, 51),
            fault=injected,
            stageFault="pre",
            scenario="stress" if shifted else "precision",
        )
    )
    if not plan(c)["ok"]:
        raise ValueError("内部基准超量程，保留此异常并检查生成范围。")
    return c


def paired(c, shifted=False):
    cache = {}

    def outcome(action, stage):
        key = (action, stage)
        if key not in cache:
            params = c if not action else c | dict(seed=c["seed"] + 1, actions=[action])
            prep = prepare(params, "pre")
            if stage == "held":
                cache[key] = run(params, "batch", 0, prep, retain=False)
            else:
                cache[key] = campaign(params, stage, prep)
        return cache[key]

    pre = outcome("", "pre")

    # The lockbox is simulated even for deferred cases so counterfactual errors
    # can be measured without sending any truth into the planner.
    def score(action):
        held = outcome(action, "held")
        errs = []
        for o in held["observations"]:
            ref = truth(c, o["id"])
            if o["value"] is None or ref <= 0:
                return False, False, None
            errs.append(abs(o["value"] / ref - 1) * 100)
        return True, held["ok"], max(errs)

    base = score("")
    result = []
    for policy in POLICIES:
        cost, probes, action, reason = 3, 0, "", ""
        ok = pre["summary"]["ok"]
        if policy == "direct":
            # Ungated baseline: use finite numbers without control checks.
            ok = True
        elif not ok and policy != "hold":
            diagnosis = diagnose(c, pre["runs"], "fixed" if policy == "fixed" else "adaptive", shifted)
            cost += diagnosis["cost"]
            probes = len(diagnosis["history"])
            action = diagnosis["action"]
            if action:
                cost += 3
                ok = outcome(action, "pre")["summary"]["ok"]
        if not ok:
            reason = "pilot"
        if ok and policy not in ("direct", "ablation"):
            cost += 3
            ok = outcome(action, "verify")["summary"]["ok"]
            if not ok:
                reason = "verification"
        if ok:
            cost += 1
        finite, checks, error = score(action)
        if ok and (not finite or policy != "direct" and not checks):
            ok = False
            reason = "measurement"
        wrong = bool(ok and error > c["tolerance"])
        result.append(
            dict(
                policy=policy,
                released=ok,
                wrong=wrong,
                success=ok and not wrong,
                action=action,
                correct_action=bool(action and action == c["fault"]),
                cost=cost,
                probes=probes,
                heldError=error,
                reason=reason,
                unmitigatedError=base[2],
            )
        )
    return result


def summarize_cases(cases):
    rows = []
    for key, title in POLICIES.items():
        records = [x for case in cases for x in case["result"] if x["policy"] == key]
        n = len(records)

        def count(field, records=records):
            return sum(r[field] for r in records)

        wrong = count("wrong")
        rows.append(
            dict(
                policy=key,
                label=title,
                n=n,
                correct=count("success"),
                wrong=wrong,
                held=n - count("released"),
                cost=count("cost") / n,
                probes=count("probes") / n,
                upper=upper(wrong, n),
                simultaneous=upper(wrong, n, 0.05 / len(POLICIES)),
                corrections=sum(bool(r["action"]) for r in records),
                attributions=count("correct_action"),
            )
        )
    return rows


def select_policy(rows, risk=0.05):
    accepted = [r for r in rows if r["simultaneous"] <= risk]
    if not accepted:
        return ""
    return min(accepted, key=lambda r: (-r["correct"], r["cost"], r["policy"]))["policy"]


def benchmark(c, n=12):
    if not isinstance(n, int) or not 4 <= n <= 600:
        raise ValueError("每组需 4–600 个独立模拟任务。")
    groups = {}
    cases = []
    selected = ""
    for split in SPLITS:
        data = []
        for i in range(n):
            params = generate(c["seed"], split, i, c["budget"])
            result = paired(params, split == "shift")
            data.append(
                dict(
                    index=i,
                    split=split,
                    seed=params["seed"],
                    profile=params["profile"],
                    fault=params["fault"],
                    result=result,
                )
            )
        groups[split] = summarize_cases(data)
        if split == "calibration":
            selected = select_policy(groups[split])
        cases += data
    return dict(
        groups=groups,
        cases=cases,
        version="cp-bench/1",
        samples=n,
        seed=c["seed"],
        budget=c["budget"],
        selected=selected,
        selectedLabel=POLICIES.get(selected, "没有策略达到示例上界"),
        origin="SIMULATED",
        risk=0.05,
        decision="simultaneous 95% Bonferroni / 5",
    )
