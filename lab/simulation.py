"""Synthetic instruments. Measured and latent fields never share a controller input.

Scenario values specify illustrative variances and mechanisms. They are not
manufacturer specifications. Conditional formation constants are hypotheses.
"""

from __future__ import annotations

import random

from protocol import kit


def stream(c, stage, index, instrument):
    # Independent named substreams keep channels paired for ablation runs.
    return random.Random(f"CP2/{c['seed']}/{stage}/{index}/{instrument}")


def noise_scale(c):
    return {"ideal": 0, "precision": 1, "stress": 5}[c["scenario"]]


def fault(c, stage, name):
    phase = c["stageFault"]
    if c["fault"] != name or stage == "forecast":
        return False
    return ["pre", "verify", "batch"].index(stage) >= ["pre", "verify", "batch"].index(phase)


def prepare(c, stage, manual=None):
    rng = stream(c, stage, 0, "mixer")
    scale = noise_scale(c)
    bias = rng.gauss(0, 0.00035 * scale)
    results, errors = [], []
    source = "MANUAL_INPUT" if manual is not None else "SIMULATED"
    for row in kit(c)[0]:
        k, v, f = row["key"], row["transfer"], row["final"]
        if manual is None:
            pipette = round(v * (1 + bias + rng.gauss(0, 0.00025 * scale)), 6)
            final = round(f * (1 + rng.gauss(0, 0.00018 * scale)), 6)
            found = row["strength"] * pipette / final
            standardized = found * (1 + rng.gauss(0, 0.00015 * scale))
        else:
            record = manual.get(k, {})
            try:
                pipette, final, standardized = (
                    float(record[x]) for x in ("transfer", "final", "standard")
                )
            except (TypeError, ValueError, KeyError):
                raise ValueError(row["label"] + " 缺少实际移取量、定容量或标定值。") from None
            if not 0 < pipette < final <= 50000 or not 0 < standardized <= row["strength"]:
                raise ValueError(row["label"] + " 的体积或标定值不合理。")
            found = row["strength"] * pipette / final
        delta = 100 * (standardized / row["target"] - 1)
        if (
            max(abs(delta), abs(100 * (found / standardized - 1)), abs(100 * (final / f - 1)))
            > c["prepLimit"]
        ):
            errors.append(row["label"] + " 的配液或标定偏差超限")
        results.append(
            row
            | dict(
                actual=round(pipette, 6),
                volume=round(final, 6),
                calculated=round(found, 8),
                use=round(standardized, 8),
                deviation=round(delta, 6),
                origin=source,
            )
        )
    return dict(
        rows=results,
        ok=not errors,
        errors=errors,
        bias=bias if not manual else None,
        source=source,
        **({"manualInput": manual} if manual is not None else {}),
        stage=stage,
        version="mixer/2",
    )
