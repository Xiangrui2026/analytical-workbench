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
