"""Aqueous ionic activity models (Ideal, Extended Debye-Hueckel, Davies, IUPAC-NEA SIT).

Provides temperature-dependent Kw(T), Debye-Hueckel A(T)/B(T), Kielland ion sizes,
SIT interaction coefficients, effective equilibrium constants, and model ablation.
"""

from __future__ import annotations

import math

ACTIVITY_MODELS = {
    "ideal": "理想溶液（γ = 1）",
    "debye_huckel": "Extended Debye–Hückel（I ≤ 0.1 M）",
    "davies": "Davies 方程（I ≤ 0.5 M）",
    "sit": "IUPAC-NEA SIT 高盐模型（I ≤ 3.5 M）",
    "pitzer": "Pitzer 离子相互作用模型（I ≤ 6.0 M）",
}

# Pitzer (1973) binary parameters (beta0, beta1, Cphi) in NaCl-like aqueous background at 25 C.
PITZER_PARAMS = {
    "H+": (0.1775, 0.2945, 0.0008),
    "OH-": (0.0864, 0.2530, 0.0044),
    "Ca2+": (0.3159, 1.6140, -0.00034),
    "Mg2+": (0.35235, 1.6815, 0.00519),
    "Cu2+": (0.2966, 1.3910, -0.0360),
    "Fe3+": (0.3500, 2.5000, 0.0050),
    "Na+": (0.0765, 0.2664, 0.00127),
    "Cl-": (0.0765, 0.2664, 0.00127),
    "Y4-": (0.1500, 0.8000, 0.0020),
    "MY2-": (0.1200, 0.6000, 0.0010),
}

# Thermodynamic 6-step protonation pKa of H6Y2+ -> Y4- (Martell & Smith NIST 46, 25 C).
EDTA_PKA = (0.0, 1.50, 2.00, 2.69, 6.13, 10.37)
# Thermodynamic log10(K_MY) for 1:1 M2+ + Y4- <-> MY2- (NIST 46, 25 C).
EDTA_LOG_K = {"Ca2+": 10.69, "Mg2+": 8.79, "Cu2+": 18.80}

# Kielland (1937) hydrated ion-size parameters a_i in nm.
KIELLAND_NM = {
    "H+": 0.90,
    "OH-": 0.35,
    "Ca2+": 0.60,
    "Mg2+": 0.80,
    "Cu2+": 0.60,
    "Fe3+": 0.90,
    "Na+": 0.40,
    "Cl-": 0.30,
    "Y4-": 0.50,
    "MY2-": 0.50,
}

# Representative IUPAC-NEA SIT specific ion interaction coefficients epsilon(i, background) in kg/mol (NaCl media).
SIT_EPSILON = {
    "H+": 0.12,
    "OH-": 0.04,
    "Ca2+": 0.14,
    "Mg2+": 0.19,
    "Cu2+": 0.08,
    "Fe3+": 0.25,
    "Na+": 0.03,
    "Cl-": 0.03,
    "Y4-": 0.10,
    "MY2-": 0.05,
}

SPECIES_CHARGE = {
    "H+": 1,
    "OH-": -1,
    "Ca2+": 2,
    "Mg2+": 2,
    "Cu2+": 2,
    "Fe3+": 3,
    "Na+": 1,
    "Cl-": -1,
    "Y4-": -4,
    "MY2-": -2,
}


def water_properties(temp_c=25.0):
    """Return (T_K, dielectric_eps, density_kg_L, A_DH, B_DH_nm) for water at 0-60 C."""
    t = max(0.0, min(60.0, float(temp_c)))
    tk = t + 273.15
    eps = 78.38 * math.exp(-0.00457 * (t - 25.0))
    rho = 0.99705 - 0.000257 * (t - 25.0) - 0.0000043 * ((t - 25.0) ** 2)
    a_dh = 1.82483e6 * math.sqrt(rho) / ((eps * tk) ** 1.5)
    b_dh = 502.916 * math.sqrt(rho) / math.sqrt(eps * tk)  # nm^-1 * (mol/L)^-1/2
    return tk, eps, rho, a_dh, b_dh


def kw_thermo(temp_c=25.0, exact_25=False):
    """Thermodynamic Kw(T) of water across 0-60 C (Harned & Robinson 1940)."""
    t = max(0.0, min(60.0, float(temp_c)))
    if exact_25 and abs(t - 25.0) < 1e-9:
        return 1e-14
    tk = t + 273.15
    pkw = 4470.99 / tk - 6.0875 + 0.01706 * tk
    return 10.0 ** (-pkw)


def ionic_strength(species):
    """Compute ionic strength I = 0.5 * sum(c_i * z_i^2) in mol/L.

    Accepts dict {species_name: conc_mol_L} or list of (conc_mol_L, charge_z).
    """
    if isinstance(species, dict):
        total = 0.0
        for name, conc in species.items():
            z = SPECIES_CHARGE.get(name, 1)
            total += max(0.0, float(conc)) * (z ** 2)
        return 0.5 * total
    return 0.5 * sum(max(0.0, float(c)) * (int(z) ** 2) for c, z in species)


def log10_gamma(charge, ionic_str, model="davies", temp_c=25.0, species=None, ion_size_nm=None, epsilon=None):
    """Return log10(gamma_i) for an ion of given charge under the selected activity model."""
    m = str(model or "ideal").lower()
    z = int(charge)
    i_val = max(0.0, float(ionic_str or 0.0))
    if m == "ideal" or z == 0 or i_val <= 0.0:
        return 0.0
    _, _, _, a_dh, b_dh = water_properties(temp_c)
    sqrt_i = math.sqrt(i_val)
    if m == "debye_huckel":
        a_nm = float(ion_size_nm) if ion_size_nm is not None else KIELLAND_NM.get(species, 0.45)
        return -(a_dh * (z ** 2) * sqrt_i) / (1.0 + b_dh * a_nm * sqrt_i)
    if m == "davies":
        return -a_dh * (z ** 2) * (sqrt_i / (1.0 + sqrt_i) - 0.3 * i_val)
    if m == "sit":
        eps_val = float(epsilon) if epsilon is not None else SIT_EPSILON.get(species, 0.08)
        return -(a_dh * (z ** 2) * sqrt_i) / (1.0 + 1.5 * sqrt_i) + eps_val * i_val
    if m == "pitzer":
        a_phi = a_dh * math.log(10.0) / 3.0  # 0.3915 at 25 C
        b = 1.2
        f_gamma = -a_phi * (sqrt_i / (1.0 + b * sqrt_i) + (2.0 / b) * math.log(1.0 + b * sqrt_i))
        beta0, beta1, c_phi = PITZER_PARAMS.get(species, (0.0765, 0.2664, 0.00127))
        x = 2.0 * sqrt_i
        g_x = 2.0 * (1.0 - (1.0 + x) * math.exp(-x)) / (x * x) if x > 1e-8 else 1.0
        ln_gamma = (z ** 2) * f_gamma + 2.0 * i_val * (beta0 + beta1 * g_x) + 1.5 * (i_val ** 2) * c_phi
        return ln_gamma / math.log(10.0)
    raise ValueError(f"不支持的活度模型 {model!r}，可选 ideal、debye_huckel、davies、sit 或 pitzer。")


def gamma(charge, ionic_str, model="davies", temp_c=25.0, species=None, ion_size_nm=None, epsilon=None):
    return 10.0 ** log10_gamma(charge, ionic_str, model, temp_c, species, ion_size_nm, epsilon)


def effective_kw(ionic_str=0.0, model="ideal", temp_c=25.0):
    """Concentration-scale Kw' = Kw(T) / (gamma_H+ * gamma_OH-)."""
    m = str(model or "ideal").lower()
    if m == "ideal" and abs(float(temp_c) - 25.0) < 1e-9:
        return 1e-14
    kw0 = kw_thermo(temp_c, exact_25=(m == "ideal"))
    g_h = gamma(1, ionic_str, m, temp_c, species="H+")
    g_oh = gamma(-1, ionic_str, m, temp_c, species="OH-")
    return kw0 / (g_h * g_oh)


def effective_k(k_thermo, z_m, z_l, z_ml, ionic_str=0.0, model="ideal", temp_c=25.0, sp_m=None, sp_l=None, sp_ml=None):
    """Concentration-scale formation constant K' = K_thermo * (gamma_M * gamma_L / gamma_ML)."""
    m = str(model or "ideal").lower()
    i_val = max(0.0, float(ionic_str or 0.0))
    if m == "ideal" or i_val <= 0.0:
        return float(k_thermo)
    log_g_m = log10_gamma(z_m, i_val, m, temp_c, species=sp_m)
    log_g_l = log10_gamma(z_l, i_val, m, temp_c, species=sp_l)
    log_g_ml = log10_gamma(z_ml, i_val, m, temp_c, species=sp_ml)
    return float(k_thermo) * (10.0 ** (log_g_m + log_g_l - log_g_ml))


def edta_alpha_y4(ph, ionic_strength=0.0, model="davies", temp_c=25.0):
    """Exact 6-step EDTA protonation fraction alpha_{Y(H)} = [Y4-] / C_EDTA with activity correction."""
    m = str(model or "ideal").lower()
    i_val = max(0.0, float(ionic_strength or 0.0))
    g_h = gamma(1, i_val, m, temp_c, species="H+")
    h_conc = (10.0 ** (-float(ph))) / max(g_h, 1e-12)
    # Charges of H_{6-k}Y^{(2-k)} for k = 0..6: +2, +1, 0, -1, -2, -3, -4
    charges = (2, 1, 0, -1, -2, -3, -4)
    ka_eff = []
    for idx, pka in enumerate(EDTA_PKA):
        z_acid = charges[idx]
        z_base = charges[idx + 1]
        g_a = gamma(z_acid, i_val, m, temp_c)
        g_b = gamma(z_base, i_val, m, temp_c, species="Y4-" if z_base == -4 else None)
        # Ka' = Ka * gamma(acid) / (gamma(H+) * gamma(base))
        ka_eff.append((10.0 ** (-pka)) * g_a / max(g_h * g_b, 1e-18))
    denom = 1.0
    prod = 1.0
    for k in range(1, 7):
        prod *= h_conc / ka_eff[6 - k]
        denom += prod
    return 1.0 / denom


def conditional_edta_k(metal, ph, ionic_strength=0.0, model="davies", temp_c=25.0):
    """Conditional formation constant K'_{M-EDTA}(pH, I, T) = K_eff(I, T) * alpha_{Y4-}(pH, I, T)."""
    sp = {"ca": "Ca2+", "mg": "Mg2+", "cu": "Cu2+"}.get(str(metal).lower(), str(metal))
    if sp not in EDTA_LOG_K:
        raise ValueError(f"不支持的 EDTA 金属物种 {metal!r}。")
    k_thermo = 10.0 ** EDTA_LOG_K[sp]
    k_eff = effective_k(k_thermo, 2, -4, -2, ionic_strength, model, temp_c, sp_m=sp, sp_l="Y4-", sp_ml="MY2-")
    alpha = edta_alpha_y4(ph, ionic_strength, model, temp_c)
    return k_eff * alpha


def activity_ablation(c):
    """Compare ideal, Extended Debye-Hueckel, Davies, and SIT at the config's ionic strength & temperature."""
    i_val = float(c.get("ionicStrength") or 0.0)
    if i_val <= 0.0:
        i_val = 0.15  # illustrative 0.15 M background electrolyte when comparing models
    temp_c = float(c.get("tempC") if c.get("tempC") is not None else 25.0)
    kw_ideal = effective_kw(0.0, "ideal", temp_c)
    eq_ph_ideal = -0.5 * math.log10(kw_ideal)
    rows = []
    for model, label in ACTIVITY_MODELS.items():
        g_h = gamma(1, i_val, model, temp_c, species="H+")
        g_oh = gamma(-1, i_val, model, temp_c, species="OH-")
        g_ca = gamma(2, i_val, model, temp_c, species="Ca2+")
        kw_eff = effective_kw(i_val, model, temp_c)
        # Activity-based pH = -log10(gamma_H+ * [H+]) at equivalence ([H+] = sqrt(Kw'))
        h_eq = math.sqrt(kw_eff)
        eq_ph = -math.log10(max(g_h * h_eq, 1e-16))
        k_ca_eff = effective_k(1.5e10, 2, -4, -2, i_val, model, temp_c, sp_m="Ca2+", sp_l="Y4-", sp_ml="MY2-")
        log_k_shift = math.log10(k_ca_eff / 1.5e10)
        applicable = (
            True
            if model in ("ideal", "pitzer")
            else (
                i_val <= 0.1
                if model == "debye_huckel"
                else (i_val <= 0.5 if model == "davies" else i_val <= 3.5)
            )
        )
        k_cond_10 = conditional_edta_k("Ca2+", 10.0, i_val, model, temp_c)
        rows.append(
            dict(
                model=model,
                labelZh=label,
                pKwEff=round(-math.log10(kw_eff), 4),
                gammaH=round(g_h, 4),
                gammaOH=round(g_oh, 4),
                gammaCa=round(g_ca, 4),
                eqPh=round(eq_ph, 4),
                deltaPhVsIdeal=round(eq_ph - eq_ph_ideal, 4),
                log10KCaShift=round(log_k_shift, 4),
                log10KCaPh10=round(math.log10(max(k_cond_10, 1e-12)), 4),
                applicable=applicable,
            )
        )
    return dict(ionicStrength=round(i_val, 4), tempC=round(temp_c, 2), models=rows)
