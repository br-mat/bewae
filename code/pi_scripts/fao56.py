#!/usr/bin/env python3
"""Standardised FAO-56 hourly reference evapotranspiration (ET0) in mm/hour.

Implements FAO Irrigation & Drainage Paper 56 (Allen et al., 1998) Eq. 53,
with the radiation chain of Chapter 3 (Eq. 21-40) and the Kasten-Czeplak
cloud attenuation used to derive Rs when only cloud cover is available
(OpenWeatherMap does not report solar radiation).

Everything returns physical units, so the output can be checked against
published values: a hot summer day in a temperate climate should reach
roughly 0.4-0.7 mm/h at solar noon and 4-7 mm/day.

References
  Penman, H.L. (1948)      the combination equation.
                           Proc. R. Soc. Lond. A 193(1032):120-145
  Monteith, J.L. (1965)    surface resistance -> Penman-Monteith.
                           Symp. Soc. Exp. Biol. 19:205-234
  Allen, Pereira, Raes & Smith (1998)
                           FAO Irrigation & Drainage Paper 56, "Crop
                           evapotranspiration", FAO, Rome. Eq. 53 (hourly
                           ET0), Ch.3 radiation chain, Table 12 Kc.
                           https://www.fao.org/4/x0490e/x0490e00.htm
  ASCE-EWRI (2005)         standardized reference ET, hourly Cn/Cd
  Kasten & Czeplak (1980)  cloud attenuation of global radiation.
                           Solar Energy 24(2):177-189

by br-mat (c) 2026, no warranty
"""

from __future__ import annotations

import math
from datetime import datetime, timezone

# --- physical constants (FAO-56) ---
GSC = 0.0820              # solar constant, MJ m-2 min-1
SIGMA_HR = 2.043e-10      # Stefan-Boltzmann, MJ K-4 m-2 hour-1  (4.903e-9 / 24)
ALBEDO = 0.23             # grass reference crop
CN_HOURLY = 37.0          # numerator constant, hourly short reference
CD_HOURLY = 0.34          # denominator wind coefficient (rs=70 s/m, ra=208/u2)
LAMBDA_INV = 0.408        # 1 / latent heat of vaporisation (1/2.45 MJ kg-1)


# ---------------------------------------------------------------- psychro ---

def svp(temp_c: float) -> float:
    """Saturation vapour pressure e0(T), kPa. FAO-56 Eq. 11."""
    return 0.6108 * math.exp(17.27 * temp_c / (temp_c + 237.3))


def svp_slope(temp_c: float) -> float:
    """Slope of the saturation vapour pressure curve, kPa/degC. Eq. 13."""
    return 4098.0 * svp(temp_c) / ((temp_c + 237.3) ** 2)


def psychrometric(pressure_kpa: float) -> float:
    """Psychrometric constant gamma, kPa/degC. Eq. 8."""
    return 0.000665 * pressure_kpa


def wind_at_2m(wind_ms: float, measured_at_m: float = 10.0) -> float:
    """Logarithmic wind profile correction to 2 m. Eq. 47.

    OpenWeatherMap reports wind at 10 m; FAO-56 requires 2 m. The factor is
    0.748 for 10 m, so skipping this inflates the aerodynamic term by ~34%.
    """
    if measured_at_m == 2.0:
        return wind_ms
    return wind_ms * 4.87 / math.log(67.8 * measured_at_m - 5.42)


# -------------------------------------------------------------- radiation ---

def _day_of_year(when_utc: datetime) -> int:
    return when_utc.timetuple().tm_yday


def extraterrestrial_hourly(when_utc: datetime, lat_deg: float, lon_deg: float,
                            period_h: float = 1.0) -> float:
    """Ra for an hourly (or shorter) period, MJ m-2 period-1. Eq. 28-33.

    when_utc is the MIDPOINT of the period. lon_deg is positive east; FAO's
    Eq. 31 is written for degrees west of Greenwich, hence the sign flip.
    """
    if when_utc.tzinfo is not None:
        when_utc = when_utc.astimezone(timezone.utc).replace(tzinfo=None)

    j = _day_of_year(when_utc)
    dr = 1.0 + 0.033 * math.cos(2.0 * math.pi * j / 365.0)          # Eq. 23
    decl = 0.409 * math.sin(2.0 * math.pi * j / 365.0 - 1.39)        # Eq. 24

    b = 2.0 * math.pi * (j - 81) / 364.0                             # Eq. 33
    sc = 0.1645 * math.sin(2 * b) - 0.1255 * math.cos(b) - 0.025 * math.sin(b)

    # Clock time is UTC, so the standard meridian Lz is 0.
    t = when_utc.hour + when_utc.minute / 60.0
    omega = math.pi / 12.0 * ((t + 0.06667 * (0.0 - (-lon_deg)) + sc) - 12.0)  # Eq. 31

    half = math.pi * period_h / 24.0
    w1, w2 = omega - half, omega + half                              # Eq. 29-30

    lat = math.radians(lat_deg)
    ra = (12.0 * 60.0 / math.pi) * GSC * dr * (
        (w2 - w1) * math.sin(lat) * math.sin(decl)
        + math.cos(lat) * math.cos(decl) * (math.sin(w2) - math.sin(w1))
    )
    return max(0.0, ra)


def clear_sky(ra: float, elevation_m: float = 0.0) -> float:
    """Rso, clear-sky solar radiation. Eq. 37."""
    return (0.75 + 2e-5 * elevation_m) * ra


def clearness_from_cloud(cloud_pct: float) -> float:
    """Rs/Rso from total cloud cover, after Kasten & Czeplak (1980).

    Rs = Rso * (1 - 0.75 * N^3.4).  The exponent matters: thin scattered
    cloud barely reduces the surface flux, while overcast cuts it to ~25%.
    A linear law over-penalises partial cloud badly (N=0.5 -> 0.63 linear
    vs 0.93 here).
    """
    n = min(max(cloud_pct / 100.0, 0.0), 1.0)
    return 1.0 - 0.75 * (n ** 3.4)


def net_radiation(rs: float, rso: float, temp_c: float, ea_kpa: float,
                  clearness: float) -> float:
    """Rn = Rns - Rnl, MJ m-2 hour-1. Eq. 38-40.

    `clearness` is passed explicitly rather than derived as rs/rso so that
    night-time (rso = 0) still gets a meaningful cloudiness factor, which is
    what FAO-56 recommends carrying over from the last daylight period.
    """
    rns = (1.0 - ALBEDO) * rs                                        # Eq. 38
    cloud_term = max(0.05, 1.35 * min(clearness, 1.0) - 0.35)
    rnl = (SIGMA_HR * (temp_c + 273.16) ** 4
           * (0.34 - 0.14 * math.sqrt(max(ea_kpa, 0.0)))
           * cloud_term)                                             # Eq. 39
    return rns - rnl                                                 # Eq. 40


def soil_heat_flux(rn: float, is_daytime: bool) -> float:
    """G for hourly periods. Eq. 45-46."""
    return 0.1 * rn if is_daytime else 0.5 * rn


# ------------------------------------------------------------------- ET0 ----

def et0_hourly(temp_c: float, rh_pct: float, wind_ms: float,
               pressure_kpa: float, cloud_pct: float,
               when_utc: datetime, lat_deg: float, lon_deg: float,
               elevation_m: float = 0.0, wind_height_m: float = 10.0,
               rs_override: float | None = None,
               clamp_negative: bool = True) -> dict:
    """FAO-56 Eq. 53 hourly reference ET0 in mm/hour.

    Returns a dict with the components so the balance between the radiation
    and aerodynamic terms can be inspected, which is the whole point of this
    rework.
    """
    u2 = wind_at_2m(wind_ms, wind_height_m)
    es = svp(temp_c)
    ea = rh_pct * es / 100.0
    delta = svp_slope(temp_c)
    gamma = psychrometric(pressure_kpa)

    ra = extraterrestrial_hourly(when_utc, lat_deg, lon_deg)
    rso = clear_sky(ra, elevation_m)
    clearness = clearness_from_cloud(cloud_pct)
    if rs_override is None:
        rs = rso * clearness
    else:
        # A measured Rs supersedes the cloud proxy, including for the
        # longwave cloudiness factor.
        rs = rs_override
        if rso > 0.0:
            clearness = min(rs / rso, 1.0)

    rn = net_radiation(rs, rso, temp_c, ea, clearness)
    daytime = rso > 0.0
    g = soil_heat_flux(rn, daytime)

    denom = delta + gamma * (1.0 + CD_HOURLY * u2)
    rad_term = LAMBDA_INV * delta * (rn - g) / denom
    aero_term = gamma * (CN_HOURLY / (temp_c + 273.0)) * u2 * (es - ea) / denom
    et0 = rad_term + aero_term

    if clamp_negative and et0 < 0.0:
        et0 = 0.0

    return {
        "et0": et0, "rad_term": rad_term, "aero_term": aero_term,
        "rn": rn, "rs": rs, "rso": rso, "ra": ra, "clearness": clearness,
        "u2": u2, "es": es, "ea": ea, "vpd": es - ea,
        "delta": delta, "gamma": gamma, "daytime": daytime,
    }


def et0(*args, **kwargs) -> float:
    """Scalar convenience wrapper."""
    return et0_hourly(*args, **kwargs)["et0"]
