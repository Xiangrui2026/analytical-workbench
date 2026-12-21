"""Paired precision / timing benchmark for the three simulated titration channels."""

from __future__ import annotations

import argparse
import csv
import json
import math
import random
import statistics
import sys
from itertools import product
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from instruments import titrate
from protocol import checked

MODES = ("fixed", "continuous", "threshold", "adaptive", "balance")
CHANNELS = ("acid", "total", "ca")


def observations(n, seed):
    """Generate the same starting material and disturbances for each policy."""
    for kind, i in product(CHANNELS, range(n)):
        rng = random.Random(f"cp-endpoint/1/{seed}/{kind}/{i}")
        nominal = 100 if kind == "acid" else 10
        target = rng.uniform(0.75, 15)
        fraction = rng.uniform(0.2, 0.85) if kind == "total" else 1
        c = checked({"seed": rng.randrange(1, 1000000000)})
        for mode in MODES:
            result = titrate(
                c
                | {
                    "controller": "adaptive" if mode == "balance" else mode,
                    "estimator": "balance" if mode == "balance" else "crossing",
                },
                "batch",
                0,
                kind,
                "sample",
                target * nominal / c["aliquot"],
                fraction,
                nominal,
                retain=False,
            )
            net = result["net"]
            yield dict(
                kind=kind,
                index=i,
                seed=c["seed"],
                mode=mode,
                estimator=result["estimator"],
                targetMl=target,
                netMl=net,
                seconds=result["seconds"],
                reads=result["count"],
                errorUl=None if net is None else (net - target) * 1000,
            )


def summaries(rows):
    table = []
    for kind, mode in product(CHANNELS, MODES):
        cases = [r for r in rows if r["kind"] == kind and r["mode"] == mode]
        errors = [r["errorUl"] for r in cases if r["errorUl"] is not None]
        if not errors:
            raise RuntimeError(f"No endpoints found: {kind} {mode}")
        absolute = sorted(map(abs, errors))
        table.append(
            dict(
                kind=kind,
                mode=mode,
                completed=len(errors),
                fits=sum(r["estimator"] == "balance" for r in cases),
                failed=len(cases) - len(errors),
                rmseUl=math.sqrt(statistics.fmean(x * x for x in errors)),
                medianAbsUl=statistics.median(absolute),
                p95AbsUl=absolute[math.ceil(0.95 * len(errors)) - 1],
                meanSeconds=statistics.fmean(r["seconds"] for r in cases),
            )
        )
    return table


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--n", type=int, default=120)
    parser.add_argument("--seed", type=int, default=7301)
    parser.add_argument("--out", type=Path, default=Path("build/controllers"))
    args = parser.parse_args()
    if not 5 <= args.n <= 2000:
        parser.error("n must be in 5..2000")
    rows = list(observations(args.n, args.seed))
    args.out.mkdir(exist_ok=True, parents=True)
    with (args.out / "trials.csv").open("w", encoding="utf8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    report = {
        "protocol": "cp-endpoint/1",
        "origin": "SIMULATED",
        "seed": args.seed,
        "n": args.n,
        "results": summaries(rows),
    }
    (args.out / "summary.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    for r in report["results"]:
        print(
            r["kind"],
            r["mode"],
            r["failed"],
            round(r["rmseUl"], 3),
            round(r["p95AbsUl"], 3),
            round(r["meanSeconds"], 2),
        )


if __name__ == "__main__":
    main()
