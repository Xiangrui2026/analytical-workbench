"""Synthetic instruments. Measured and latent fields never share a controller input.

Scenario values specify illustrative variances and mechanisms. They are not
manufacturer specifications. Conditional formation constants are hypotheses.
"""
from __future__ import annotations
import math
import random
from statistics import fmean
from protocol import kit, UV, CA, MG, CACO3


def stream(c, stage, index, instrument):
    # Independent named substreams keep channels paired for ablation runs.
    return random.Random(f"CP2/{c['seed']}/{stage}/{index}/{instrument}")


def noise_scale(c):
    return {"ideal": 0, "precision": 1, "stress": 5}[c["scenario"]]


def fault(c, stage, name):
    phase = c["stageFault"]
    if c["fault"] != name or stage == "forecast":
        return False
    return ["pre","verify","batch"].index(stage) >= ["pre","verify","batch"].index(phase)


def prepare(c, stage, manual=None):
    rng = stream(c, stage, 0, "mixer")
    scale = noise_scale(c)
    bias = rng.gauss(0, .00035*scale)
    results, errors = [], []
    source = "MANUAL_INPUT" if manual is not None else "SIMULATED"
    for row in kit(c)[0]:
        k, v, f = row["key"], row["transfer"], row["final"]
        if manual is None:
            pipette = round(v*(1+bias+rng.gauss(0,.00025*scale)),6)
            final = round(f*(1+rng.gauss(0,.00018*scale)),6)
            found = row["strength"] * pipette/final
            standardized = found*(1+rng.gauss(0,.00015*scale))
        else:
            record = manual.get(k, {})
            try:
                pipette, final, standardized = (float(record[x]) for x in ("transfer","final","standard"))
            except (TypeError, ValueError, KeyError):
                raise ValueError(row["label"]+" 缺少实际移取量、定容量或标定值。") from None
            if not 0 < pipette < final <= 50000 or not 0 < standardized <= row["strength"]:
                raise ValueError(row["label"]+" 的体积或标定值不合理。")
            found = row["strength"] * pipette/final
        delta = 100*(standardized/row["target"]-1)
        if max(abs(delta), abs(100*(found/standardized-1)), abs(100*(final/f-1))) > c["prepLimit"]:
            errors.append(row["label"]+" 的配液或标定偏差超限")
        results.append(row | dict(actual=round(pipette,6), volume=round(final,6),
                                  calculated=round(found,8), use=round(standardized,8),
                                  deviation=round(delta,6), origin=source))
    return dict(rows=results, ok=not errors, errors=errors, bias=bias if not manual else None,
                source=source, stage=stage, version="mixer/2")


def acid_ph(acid, volume, base, added):
    """mmol/L, mL. Ideal electroneutrality at 25 °C (S03)."""
    d = (acid*volume - base*added)/((volume+added)*1000)
    s = math.hypot(d, 2e-7)
    return -math.log10((d+s)/2 if d >= 0 else 2e-14/(s-d))


def complexation(calcium, magnesium, ligand, kca=1.5e10, kmg=1.7e8):
    """Solve Y_T = Y_f + sum(MY) at fixed pH. All inputs in mol/L."""
    if min(calcium, magnesium, ligand) < 0:
        raise ValueError("物料量不能为负")
    lo, hi = 0., ligand
    tolerance = 1e-14 * max(ligand,calcium+magnesium,1e-14)
    for _ in range(90):
        y = (lo+hi)*.5
        bound = calcium*(kca*y/(1+kca*y)) + magnesium*(kmg*y/(1+kmg*y))
        residual = y+bound-ligand
        if abs(residual) <= tolerance:
            break
        if residual > 0:
            hi = y
        else:
            lo = y
    ca = calcium/(1+kca*y)
    mg = magnesium/(1+kmg*y)
    return ca, mg, y, residual


def sensor(kind, molar, ca_fraction, aliquot, titrant, volume):
    if kind=="acid":
        return acid_ph(molar, aliquot, titrant, volume), 0.
    metals = molar * aliquot/(1000*(aliquot+volume))
    ligand = titrant * volume/(1000*(aliquot+volume))
    ca, mg, _, residual = complexation(metals*ca_fraction, metals*(1-ca_fraction), ligand)
    return -math.log10(max(ca+mg, 1e-14)), abs(residual)


class Endpoint:
    """Causal adaptive step controller. Only the observed sensor feeds this object."""
    def __init__(self, c, kind):
        self.control = c["controller"]
        self.step = c["step"]
        self.cut = {"acid":7., "total":5.83, "ca":6.62}[kind]
        self.zone = 2.8 if kind=="acid" else 1.3
        self.prev = None
        self.crossing = None

    def update(self, v, signal):
        if self.prev:
            x, y = self.prev
            if y < self.cut <= signal and self.crossing is None:
                self.crossing = x+(v-x)*(self.cut-y)/(signal-y)
        self.prev = v, signal
        if self.crossing is not None and signal >= self.cut+.35:
            return 0.
        if self.control != "adaptive" or self.crossing is not None:
            return self.step
        gap = self.cut - signal
        if gap < self.zone*.65:
            return min(.003,self.step)
        if gap < self.zone:
            return min(.015,self.step)
        return self.step


def titrate(c, stage, index, kind, role, molar, ca_fraction, titrant, retain=True):
    rng = stream(c,stage,index,kind+"."+role)
    scale = noise_scale(c)
    control = Endpoint(c,kind)
    aliquot = c["aliquot"] * (1+rng.gauss(0,.0002*scale))
    cal = rng.gauss(0, .00012*scale)
    baseline = rng.gauss(0,.0007*scale)
    lag = fault(c,stage,"lag")
    drift = fault(c,stage,"drift")
    preblank = max(0, .012 + rng.gauss(0,.0006*scale))
    blank = round(max(0, preblank+rng.gauss(0,.0004*scale)), 3)
    wait = c["mixSec"] if scale else 30
    if c["controller"]=="continuous" and scale:
        wait = max(.1, c["step"]/.25)
    if "lag" in c["actions"]:
        wait = max(16,wait)
    tau_m, tau_s = (3.0,4.0) if lag else (.16,.21)
    dt = max(.1, round(wait*10)/10)
    z_m, z_s = math.exp(-dt/tau_m), math.exp(-dt/tau_s)
    v = mixed = elapsed = actual = peak_residual = 0.
    last = None
    trace = []
    count=0
    while v <= 20:
        net = max(actual-preblank,0)
        mixed = net+(mixed-net)*z_m
        ideal, residual = sensor(kind,molar,ca_fraction,aliquot,titrant,mixed)
        peak_residual = max(peak_residual,residual)
        filtered = ideal if last is None else ideal+(last-ideal)*z_s
        db = (.7 if drift else .001*scale)*v/20
        if drift and "drift" in c["actions"]:
            db *= .015
        signal = round(filtered+baseline+rng.gauss(0,.00075*scale)+db,3)
        inc = control.update(v,signal)
        last = filtered
        if retain:
            trace.append([v,signal,round(actual,6),round(elapsed,2),round(25+rng.gauss(0,.02*scale),2),
                          round(mixed,6),round(ideal,6)])
        else:
            rng.gauss(0,.02*scale)
        count+=1
        if inc == 0 or v == 20:
            break
        new_v = min(20.,round(v+inc,3))
        actual += max(0,(new_v-v)*(1+cal)+rng.gauss(0,.000012*scale))
        v = new_v
        elapsed += dt
    cross = control.crossing
    return dict(initial=0, final=cross, blank=blank, net=None if cross is None else cross-blank,
                stop=v, seconds=round(elapsed,2), count=count, trace=trace, residual=peak_residual,
                offset=baseline, origin="SIMULATED", criterion=control.cut,
                theoretical=molar*aliquot/titrant, role=role, maxVolume=20,
                columns=["mL","pH" if kind=="acid" else "pM","delivered_mL","t_s","temp_C","mixed_mL","equilibrium"])


def manual_titration(raw, key):
    try:
        first,last,blank = (float(raw[key][i]) for i in ("start","end","blank"))
    except (TypeError,ValueError,KeyError):
        raise ValueError("请录入全部初读、终读和空白值。") from None
    if not (0 <= first < last <= 20 and 0 <= blank < last-first):
        raise ValueError("滴定记录需满足 0 ≤ 初读 < 终读 ≤ 20 mL，且空白低于毛耗量。")
    return dict(initial=first, final=last, blank=blank, net=last-first-blank,
                origin="MANUAL_INPUT", trace=[], role=key.split("_")[-1], columns=[])


def fit(points):
    xs,ys = zip(*points)
    mx,my = fmean(xs),fmean(ys)
    xx = sum((x-mx)**2 for x in xs)
    yy = sum((y-my)**2 for y in ys)
    if xx <= 1e-15 or yy <= 1e-15:
        raise ValueError("标定响应无变化，无法拟合。")
    slope = sum((x-mx)*(y-my) for x,y in points)/xx
    if slope <= 1e-9:
        raise ValueError("当前波长响应不足，请复核空白、波长与标准范围。")
    intercept = my-slope*mx
    residuals = [y-slope*x-intercept for x,y in points]
    return slope,intercept,1-sum(x*x for x in residuals)/yy,residuals


def optics(c, stage, index, b, value, prep, retain=True):
    peak, top, *_ = UV[b]
    rng = stream(c,stage,index,b+".optical")
    scale = noise_scale(c)
    path = c["path"]/10
    wave = c["wl"+b.title()]
    shift = rng.gauss(0,.07*scale)
    dark = rng.gauss(0,.00012*scale)
    drift = .035 if fault(c,stage,"drift") else rng.gauss(0,.00012*scale)
    # Matrix suppression, independent of the calibration standards.
    recovery = .83 if fault(c,stage,"matrix") else 1+rng.gauss(0,.001*scale)
    delta = .1 if fault(c,stage,"interferent") else 0
    late = fault(c,stage,"lag")
    contaminated = fault(c,stage,"unknown")
    if "matrix" in c["actions"]:
        recovery = 1+(recovery-1)*.06
    if "interferent" in c["actions"]:
        delta *= .02
    t = 8*c["mixSec"] if not "lag" in c["actions"] else max(180,8*c["mixSec"])
    equil = 1-math.exp(-t/(25 if late else .7)) if scale or late else 1.
    def observe(nm, concentration, elapsed, sample=False):
        lam = nm + shift
        gauss = math.exp(-.5*((lam-peak)/24)**2)
        a = .85*path*gauss*concentration/top
        if sample:
            a *= recovery * equil
            a += delta*math.exp(-.5*((lam-peak-18)/34)**2)
            if contaminated:
                a += .09*gauss
        observed = dark + drift*elapsed + a + rng.gauss(0,.00005*scale)
        ref = 100000*(1+rng.gauss(0,.0002*scale))
        intensity = ref*10**(-observed)
        corrected = observed - (drift*elapsed if "drift" in c["actions"] else 0.)
        return [round(nm,2),round(corrected,4),round(ref,3),round(intensity,3),round(elapsed,4),round(observed,6)]
    stock = 1.0
    if fault(c,stage,"stock"):
        stock = 1.001 if "stock" in c["actions"] else 1.12
    standards = [r for r in prep["rows"] if r["sku"]==b]
    raw = [observe(wave,0.,0.)]
    points = [[0,raw[0][1]]]
    for j,row in enumerate(standards,1):
        actual = (row["calculated"] if row["origin"]=="SIMULATED" else row["use"]) * stock
        raw.append(observe(wave,actual,j*.08))
        points.append([row["use"],raw[-1][1]])
    k,intercept,r2,residuals = fit(points)
    x = value / c["dilution"]*(1+rng.gauss(0,.00045*scale))
    sample = observe(wave,x,.64,True)
    ref = observe(wave,top*.45,.78)
    spike = observe(wave,x+top*.15,.9,True) if c["spike"] else None
    end = observe(wave,0,1)
    def inv(p):
        return (p[1]-intercept)/k
    scan = [observe(nm,x,.64,True) for nm in range(350,752,2)] if retain else []
    rv = inv(ref)/(.45*top)*100
    return dict(value=inv(sample)*c["dilution"], refPct=rv, blank=max(abs(end[1]),abs(raw[0][1])),
                recPct=(inv(spike)-inv(sample))/(.15*top)*100 if spike else None,
                wave=wave, slope=k, intercept=intercept, r2=r2, sample=sample, ref=ref, spike=spike,
                residuals=residuals, end=end, standards=raw, points=points, scan=scan,
                columns=["nm","abs","I0","I","time_fraction","abs_raw"],
                low=points[1][0], high=points[-1][0], origin="SIMULATED")
