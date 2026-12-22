"""UV-Vis calibration, synthetic spectra and independent optical controls."""

from __future__ import annotations

import math
from statistics import fmean

from protocol import UV
from sample_path import processed
from simulation import fault, noise_scale, stream


def fit(points):
    xs, ys = zip(*points, strict=True)
    mx, my = fmean(xs), fmean(ys)
    xx = sum((x - mx) ** 2 for x in xs)
    yy = sum((y - my) ** 2 for y in ys)
    if xx <= 1e-15 or yy <= 1e-15:
        raise ValueError("标定响应无变化，无法拟合。")
    slope = sum((x - mx) * (y - my) for x, y in points) / xx
    if slope <= 1e-9:
        raise ValueError("当前波长响应不足，请复核空白、波长与标准范围。")
    intercept = my - slope * mx
    residuals = [y - slope * x - intercept for x, y in points]
    return slope, intercept, 1 - sum(x * x for x in residuals) / yy, residuals


def optics(c, stage, index, b, value, prep, retain=True, process=None):
    peak, top, *_ = UV[b]
    rng = stream(c, stage, index, b + ".optical")
    scale = noise_scale(c)
    path = c["path"] / 10
    wave = c["wl" + b.title()]
    shift = rng.gauss(0, 0.07 * scale)
    dark = rng.gauss(0, 0.00012 * scale)
    drift = 0.035 if fault(c, stage, "drift") else rng.gauss(0, 0.00012 * scale)
    # Matrix suppression, independent of the calibration standards.
    recovery = 0.83 if fault(c, stage, "matrix") else 1 + rng.gauss(0, 0.001 * scale)
    delta = 0.1 if fault(c, stage, "interferent") else 0
    late = fault(c, stage, "lag")
    contaminated = fault(c, stage, "unknown")
    if "matrix" in c["actions"]:
        recovery = 1 + (recovery - 1) * 0.06
    if "interferent" in c["actions"]:
        delta *= 0.02
    t = 8 * c["mixSec"] if "lag" not in c["actions"] else max(180, 8 * c["mixSec"])
    equil = 1 - math.exp(-t / (25 if late else 0.7)) if scale or late else 1.0
    stray = max(0.0, float(c.get("strayLight") or 0.0))

    def observe(nm, concentration, elapsed, sample=False):
        lam = nm + shift
        gauss = math.exp(-0.5 * ((lam - peak) / 24) ** 2)
        a = 0.85 * path * gauss * concentration / top
        if sample:
            a *= recovery * equil
            a += delta * math.exp(-0.5 * ((lam - peak - 18) / 34) ** 2)
            if contaminated:
                a += 0.09 * gauss
        if stray > 0.0 and a > 0.0:
            a = -math.log10((10.0 ** (-a) + stray) / (1.0 + stray))
        observed = dark + drift * elapsed + a + rng.gauss(0, 0.00005 * scale)
        ref = 100000 * (1 + rng.gauss(0, 0.0002 * scale))
        intensity = ref * 10 ** (-observed)
        corrected = observed - (drift * elapsed if "drift" in c["actions"] else 0.0)
        return [
            round(nm, 2),
            round(corrected, 4),
            round(ref, 3),
            round(intensity, 3),
            round(elapsed, 4),
            round(observed, 6),
        ]

    stock = 1.0
    if fault(c, stage, "stock"):
        stock = 1.001 if "stock" in c["actions"] else 1.12
    standards = [r for r in prep["rows"] if r["sku"] == b]
    raw = [observe(wave, 0.0, 0.0)]
    points = [[0, raw[0][1]]]
    for j, row in enumerate(standards, 1):
        actual = (row["calculated"] if row["origin"] == "SIMULATED" else row["use"]) * stock
        raw.append(observe(wave, actual, j * 0.08))
        points.append([row["use"], raw[-1][1]])
    k, intercept, r2, residuals = fit(points)
    x = value / c["dilution"] * (1 + rng.gauss(0, 0.00045 * scale))
    x = processed(x, top, process)
    sample = observe(wave, x, 0.64, True)
    ref = observe(wave, top * 0.45, 0.78)
    spike = (
        observe(wave, x + top * 0.15 * (process["retainedFraction"] if process else 1), 0.9, True)
        if c["spike"]
        else None
    )
    end = observe(wave, 0, 1)

    def inv(p):
        return (p[1] - intercept) / k

    # Compact benchmark mode omits stored trajectories only. All checks
    # including the observed peak run identically in both modes.
    scan = [observe(nm, x, 0.64, True) for nm in range(350, 752, 2)]
    observed_peak = max(scan, key=lambda pt: pt[1])[0]
    rv = inv(ref) / (0.45 * top) * 100
    return dict(
        value=inv(sample) * c["dilution"],
        refPct=rv,
        blank=max(abs(end[1]), abs(raw[0][1])),
        recPct=(inv(spike) - inv(sample)) / (0.15 * top) * 100 if spike else None,
        wave=wave,
        slope=k,
        intercept=intercept,
        r2=r2,
        sample=sample,
        ref=ref,
        spike=spike,
        residuals=residuals,
        end=end,
        standards=raw,
        points=points,
        scan=scan if retain else [],
        observedPeak=observed_peak,
        columns=["nm", "abs", "I0", "I", "time_fraction", "abs_raw"],
        low=points[1][0],
        high=points[-1][0],
        origin="SIMULATED",
    )


def manual_optics(c, b, prep, readings):
    """Fit only the operator's absorbances. Never synthesize a spectrum or a missing signal."""

    def read(group, key):
        value = (readings or {}).get(b + "_" + group, {}).get(key)
        if type(value) not in (int, float) or not math.isfinite(value):
            raise ValueError(f"{b} 缺少人工光度记录 {key}。")
        if not (190 <= value <= 1100 if key == "peak" else -5 <= value <= 10):
            raise ValueError(f"{b} 的 {key} 超出读数范围。请核对单位。")
        return value

    top = UV[b][1]
    wave = c["wl" + b.title()]
    xs = [0.0] + [row["use"] for row in prep["rows"] if row["sku"] == b]
    ys = [read("low" if i < 3 else "high", f"s{i}") for i in range(6)]
    if len(xs) != 6 or any(a >= d for a, d in zip(xs, xs[1:], strict=False)):
        raise ValueError("S0–S5 必须为递增的六个标定点。")
    points = [[x, y] for x, y in zip(xs, ys, strict=True)]
    slope, offset, r2, residuals = fit(points)
    sample = read("read", "sample")
    ref = read("read", "reference")
    spike = read("read", "spike") if c["spike"] else None
    end = read("qc", "end")
    negative = read("qc", "negative")
    return dict(
        value=(sample - offset) / slope * c["dilution"],
        refPct=(ref - offset) / slope / (0.45 * top) * 100,
        blank=max(abs(end), abs(ys[0])),
        recPct=(spike - sample) / slope / (0.15 * top) * 100 if spike is not None else None,
        wave=wave,
        slope=slope,
        intercept=offset,
        r2=r2,
        sample=[wave, sample],
        ref=[wave, ref],
        spike=[wave, spike] if spike is not None else None,
        residuals=residuals,
        end=[wave, end],
        standards=[[wave, y] for y in ys],
        points=points,
        scan=[],
        negativeAbs=negative,
        negativeMatrixPct=(negative - offset) / slope / top * 100,
        observedPeak=read("qc", "peak"),
        columns=["nm", "abs"],
        low=xs[1],
        high=xs[-1],
        origin="MANUAL_UNVERIFIED",
    )
