"""Candidate endpoint estimators for approximate 1:1 complexation.

Only indicated volume and sensor response are inputs. The local model follows
from V - Ve ~ free ligand - free metal when their product changes slowly.
It is a project hypothesis for synthetic data, not a standard method.
"""

from __future__ import annotations

from math import log10, sqrt
from statistics import fmean


def local_balance(points, crossing):
    """Return diagnostics even if the fit is rejected. Never extrapolate."""
    if crossing is None or len(points) < 6:
        return {"accepted": False, "reason": "missing crossing"}
    # Center on the steepest local slope in the final part of the trace.
    left, right = max(
        zip(points, points[1:], strict=False),
        key=lambda pair: (pair[1][1] - pair[0][1]) / (pair[1][0] - pair[0][0]),
    )
    center = (left[1] + right[1]) / 2
    focus = [(v, p) for v, p in points if abs(p - center) <= 0.68]
    if len(focus) < 6 or focus[-1][1] - focus[0][1] < 0.86:
        return {"accepted": False, "reason": "insufficient near-endpoint data"}
    # V = e + a*10**(pM-center) - b*10**(center-pM), with a,b > 0.
    # Eliminate the intercept by centering, then solve a small 2x2 system.
    obs = [(v, 10 ** (p - center), -(10 ** (center - p))) for v, p in focus]
    mv, mx, my = (fmean(series) for series in zip(*obs, strict=True))
    rows = [(v - mv, x - mx, y - my) for v, x, y in obs]
    xx = sum(x * x for v, x, y in rows)
    xy = sum(x * y for v, x, y in rows)
    yy = sum(y * y for v, x, y in rows)
    vx = sum(v * x for v, x, y in rows)
    vy = sum(v * y for v, x, y in rows)
    det = xx * yy - xy * xy
    if det <= 1e-6 * xx * yy:
        return {"accepted": False, "reason": "near-collinear signals"}
    a = (vx * yy - vy * xy) / det
    b = (vy * xx - vx * xy) / det
    if a <= 0 or b <= 0:
        return {"accepted": False, "reason": "coefficient sign"}
    root = mv - a * mx - b * my
    root_signal = center + log10(b / a) * 0.5
    residual = sqrt(fmean((v - a * x - b * y) ** 2 for v, x, y in rows))
    bracket = focus[0][0] < root < focus[-1][0] and focus[0][1] < root_signal < focus[-1][1]
    ok = bracket and residual <= 0.002 and abs(root - crossing) <= 0.12
    return dict(
        accepted=ok,
        points=len(rows),
        estimate=root,
        signal=root_signal,
        center=center,
        a=a,
        b=b,
        residualMl=residual,
        reason="accepted" if ok else "range or residual",
    )


def _linear_fit(xs, ys):
    mx, my = fmean(xs), fmean(ys)
    xx = sum((x - mx) ** 2 for x in xs)
    yy = sum((y - my) ** 2 for y in ys)
    if xx <= 1e-18 or yy <= 1e-18:
        return None
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys, strict=True)) / xx
    intercept = my - slope * mx
    ss_res = sum((y - (slope * x + intercept)) ** 2 for x, y in zip(xs, ys, strict=True))
    r2 = 1.0 - ss_res / yy
    return slope, intercept, r2


def gran_endpoint(points, v0, mode="acid_base", kw_eff=1e-14):
    """Gran (1952) potentiometric linearization endpoint estimator.

    Uses G1 = (V0 + V) * 10^(-pH) on the acid branch and G2 = (V0 + V) * 10^(pH - pKw)
    on the base branch to locate the equivalence volume without relying on a fixed pH cut.
    """
    if len(points) < 6 or v0 <= 0:
        return dict(accepted=False, estimate=None, reason="insufficient data")
    pkw = -log10(max(float(kw_eff), 1e-20))
    acid_pts = [(v, (v0 + v) * (10.0 ** (-ph))) for v, ph in points if 1.0 <= ph <= 5.5]
    base_pts = [(v, (v0 + v) * (10.0 ** (ph - pkw))) for v, ph in points if 8.5 <= ph <= 13.0]

    acid_est = acid_r2 = None
    if len(acid_pts) >= 3:
        fit1 = _linear_fit([p[0] for p in acid_pts], [p[1] for p in acid_pts])
        if fit1 and fit1[0] < -1e-12:
            acid_est = -fit1[1] / fit1[0]
            acid_r2 = fit1[2]

    base_est = base_r2 = None
    if len(base_pts) >= 3:
        fit2 = _linear_fit([p[0] for p in base_pts], [p[1] for p in base_pts])
        if fit2 and fit2[0] > 1e-12:
            base_est = -fit2[1] / fit2[0]
            base_r2 = fit2[2]

    valid_acid = acid_est is not None and acid_r2 is not None and acid_r2 >= 0.995
    valid_base = base_est is not None and base_r2 is not None and base_r2 >= 0.995
    v_min, v_max = points[0][0], points[-1][0]
    if valid_acid and valid_base:
        est = 0.5 * (acid_est + base_est)
    elif valid_acid:
        est = acid_est
    elif valid_base:
        est = base_est
    else:
        return dict(
            accepted=False,
            estimate=None,
            acidEstimate=acid_est,
            baseEstimate=base_est,
            acidR2=acid_r2,
            baseR2=base_r2,
            reason="insufficient linear branch",
        )
    bracketed = v_min <= est <= v_max
    ok = bracketed and (valid_acid or valid_base)
    return dict(
        accepted=ok,
        mode=mode,
        estimate=est,
        acidEstimate=acid_est,
        baseEstimate=base_est,
        acidR2=round(acid_r2, 6) if acid_r2 is not None else None,
        baseR2=round(base_r2, 6) if base_r2 is not None else None,
        acidPoints=len(acid_pts),
        basePoints=len(base_pts),
        bracketed=bracketed,
        reason="accepted" if ok else "out of bracket",
    )
