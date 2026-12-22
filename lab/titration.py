"""Ideal chemistry, causal endpoint control and manual titration records."""

from __future__ import annotations

import math

from activity import effective_k, effective_kw, gamma
from endpoint import local_balance
from simulation import fault, noise_scale, stream


def acid_ph(acid, volume, base, added, ionic_strength=0.0, activity_model="ideal", temp_c=25.0):
    """mmol/L, mL. Electroneutrality with optional Debye-Hueckel/Davies/SIT activity correction."""
    d = (acid * volume - base * added) / ((volume + added) * 1000)
    if activity_model == "ideal" and abs(temp_c - 25.0) < 1e-9:
        s = math.hypot(d, 2e-7)
        return -math.log10((d + s) / 2 if d >= 0 else 2e-14 / (s - d))
    i_eff = float(ionic_strength or 0.0)
    if i_eff <= 0.0:
        # Estimate background ionic strength from salt formed + excess strong electrolyte
        i_eff = (acid * volume + base * added) / ((volume + added) * 1000.0)
    kw_eff = effective_kw(i_eff, activity_model, temp_c)
    s = math.hypot(d, 2.0 * math.sqrt(kw_eff))
    h_conc = (d + s) / 2.0 if d >= 0 else (2.0 * kw_eff) / (s - d)
    g_h = gamma(1, i_eff, activity_model, temp_c, species="H+")
    return -math.log10(max(g_h * h_conc, 1e-16))


def complexation(calcium, magnesium, ligand, kca=1.5e10, kmg=1.7e8):
    """Solve Y_T = Y_f + sum(MY) at fixed pH. All inputs in mol/L."""
    if min(calcium, magnesium, ligand) < 0:
        raise ValueError("物料量不能为负")
    lo, hi = 0.0, ligand
    tolerance = 1e-14 * max(ligand, calcium + magnesium, 1e-14)
    for _ in range(90):
        y = (lo + hi) * 0.5
        bound = calcium * (kca * y / (1 + kca * y)) + magnesium * (kmg * y / (1 + kmg * y))
        residual = y + bound - ligand
        if abs(residual) <= tolerance:
            break
        if residual > 0:
            hi = y
        else:
            lo = y
    ca = calcium / (1 + kca * y)
    mg = magnesium / (1 + kmg * y)
    return ca, mg, y, residual


def sensor(kind, molar, ca_fraction, aliquot, titrant, volume, ionic_strength=0.0, activity_model="ideal", temp_c=25.0):
    if kind == "acid":
        return acid_ph(molar, aliquot, titrant, volume, ionic_strength, activity_model, temp_c), 0.0
    metals = molar * aliquot / (1000 * (aliquot + volume))
    ligand = titrant * volume / (1000 * (aliquot + volume))
    i_eff = float(ionic_strength or 0.0)
    if activity_model != "ideal" and i_eff <= 0.0:
        i_eff = max(0.05, 3.0 * metals + 6.0 * ligand)
    if kind == "cu_tit":
        # Single-metal Cu(II)-EDTA scenario with optional activity-corrected K'.
        k_cu = effective_k(1e12, 2, -4, -2, i_eff, activity_model, temp_c, sp_m="Cu2+", sp_l="Y4-", sp_ml="MY2-")
        free, _, _, residual = complexation(metals, 0, ligand, kca=k_cu)
        return -math.log10(max(free, 1e-14)), abs(residual)
    k_ca = effective_k(1.5e10, 2, -4, -2, i_eff, activity_model, temp_c, sp_m="Ca2+", sp_l="Y4-", sp_ml="MY2-")
    k_mg = effective_k(1.7e8, 2, -4, -2, i_eff, activity_model, temp_c, sp_m="Mg2+", sp_l="Y4-", sp_ml="MY2-")
    ca, mg, _, residual = complexation(metals * ca_fraction, metals * (1 - ca_fraction), ligand, kca=k_ca, kmg=k_mg)
    return -math.log10(max(ca + mg, 1e-14)), abs(residual)


class Endpoint:
    """Causal adaptive step controller. Only the observed sensor feeds this object."""

    def __init__(self, c, kind):
        self.use_balance = (
            kind != "acid" and c["estimator"] == "balance" and c["controller"] == "adaptive"
        )
        self.control = c["controller"]
        self.step = c["step"]
        self.cut = {"acid": 7.0, "total": 5.83, "ca": 6.62, "cu_tit": 8.3}[kind]
        self.zone = 2.8 if kind == "acid" else 1.3
        self.start_signal = None
        self.ceiling = self.step
        self.prev = None
        self.crossing = None

    def update(self, v, signal):
        if self.start_signal is None:
            self.start_signal = signal
        if self.prev:
            x, y = self.prev
            if y < self.cut <= signal and self.crossing is None:
                self.crossing = x + (v - x) * (self.cut - y) / (signal - y)
            # For a monotone log signal in the pre-equivalence region, the
            # latest two readings suggest a remaining-volume scale. Restrict
            # the *next* step with it. This never estimates the reported
            # crossing, which still requires measured points on both sides.
            rise = signal - self.start_signal
            delta = signal - y
            if self.control == "adaptive" and rise > 0.2 and delta > 0.012 and v > x:
                distance = (v - x) / math.expm1(min(delta, 3) * math.log(10))
                self.ceiling = min(self.ceiling, max(0.002, round(0.25 * distance, 3)))
        self.prev = v, signal
        if self.crossing is not None and signal >= self.cut + 0.35:
            return 0.0
        if self.crossing is not None and self.use_balance:
            return min(self.ceiling, 0.002)
        if self.control not in ("adaptive", "threshold") or self.crossing is not None:
            return self.step
        gap = self.cut - signal
        if gap < self.zone * 0.65:
            return min(0.003, self.ceiling)
        if gap < self.zone:
            return min(0.015, self.ceiling)
        return self.ceiling


def titrate(c, stage, index, kind, role, molar, ca_fraction, titrant, retain=True):
    rng = stream(c, stage, index, kind + "." + role)
    scale = noise_scale(c)
    control = Endpoint(c, kind)
    aliquot = c["aliquot"] * (1 + rng.gauss(0, 0.0002 * scale))
    cal = rng.gauss(0, 0.00012 * scale)
    baseline = rng.gauss(0, 0.0007 * scale)
    lag = fault(c, stage, "lag")
    drift = fault(c, stage, "drift")
    preblank = max(0, 0.012 + rng.gauss(0, 0.0006 * scale))
    blank = round(max(0, preblank + rng.gauss(0, 0.0004 * scale)), 3)
    wait = c["mixSec"] if scale else 30
    if c["controller"] == "continuous" and scale:
        wait = max(0.1, c["step"] / 0.25)
    if "lag" in c["actions"]:
        wait = max(16, wait)
    if lag:
        tau_m, tau_s = 3.0, 4.0
    elif c.get("dynamicLag"):
        tau_m, tau_s = 1.2, 1.8
    else:
        tau_m, tau_s = 0.16, 0.21
    dt = max(0.1, round(wait * 10) / 10)
    z_m, z_s = math.exp(-dt / tau_m), math.exp(-dt / tau_s)
    v = mixed = elapsed = actual = peak_residual = 0.0
    last = None
    trace = []
    sensor_history = []
    count = 0
    while v <= 20:
        net = max(actual - preblank, 0)
        mixed = net + (mixed - net) * z_m
        ideal, residual = sensor(
            kind,
            molar,
            ca_fraction,
            aliquot,
            titrant,
            mixed,
            ionic_strength=c.get("ionicStrength", 0.0),
            activity_model=c.get("activityModel", "ideal"),
            temp_c=c.get("tempC", 25.0),
        )
        peak_residual = max(peak_residual, residual)
        filtered = ideal if last is None else ideal + (last - ideal) * z_s
        db = (0.7 if drift else 0.001 * scale) * v / 20
        if drift and "drift" in c["actions"]:
            db *= 0.015
        signal = round(filtered + baseline + rng.gauss(0, 0.00075 * scale) + db, 3)
        inc = control.update(v, signal)
        if control.use_balance:
            sensor_history.append((v, signal))
        last = filtered
        if retain:
            trace.append(
                [
                    v,
                    signal,
                    round(actual, 6),
                    round(elapsed, 2),
                    round(25 + rng.gauss(0, 0.02 * scale), 2),
                    round(mixed, 6),
                    round(ideal, 6),
                ]
            )
        else:
            rng.gauss(0, 0.02 * scale)
        count += 1
        if inc == 0 or v == 20:
            break
        new_v = min(20.0, round(v + inc, 3))
        actual += max(0, (new_v - v) * (1 + cal) + rng.gauss(0, 0.000012 * scale))
        v = new_v
        elapsed += dt
    cross = control.crossing
    balance = local_balance(sensor_history, cross) if control.use_balance else {}
    if balance.get("accepted"):
        cross = balance["estimate"]
    return dict(
        estimator="balance" if balance.get("accepted") else "crossing",
        balance=balance,
        crossing=control.crossing,
        initial=0,
        final=cross,
        blank=blank,
        net=None if cross is None else cross - blank,
        stop=v,
        seconds=round(elapsed, 2),
        count=count,
        trace=trace,
        residual=peak_residual,
        offset=baseline,
        origin="SIMULATED",
        criterion=control.cut,
        theoretical=molar * aliquot / titrant,
        role=role,
        maxVolume=20,
        columns=[
            "mL",
            "pH" if kind == "acid" else "pM",
            "delivered_mL",
            "t_s",
            "temp_C",
            "mixed_mL",
            "equilibrium",
        ],
    )


def manual_titration(raw, key):
    try:
        first, last, blank = (float(raw[key][i]) for i in ("start", "end", "blank"))
    except (TypeError, ValueError, KeyError):
        raise ValueError("请录入全部初读、终读和空白值。") from None
    if not (0 <= first < last <= 20 and 0 <= blank < last - first):
        raise ValueError("滴定记录需满足 0 ≤ 初读 < 终读 ≤ 20 mL，且空白低于毛耗量。")
    return dict(
        initial=first,
        final=last,
        blank=blank,
        net=last - first - blank,
        origin="MANUAL_INPUT",
        trace=[],
        role=key.split("_")[-1],
        columns=[],
    )
