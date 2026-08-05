# estimate_water_loss.py V4
# by br-mat (c) 2024/2026, no waranty
#
# V4 changes vs V3:
#   - reference_et0() now delegates to fao56.et0_hourly(), the standardised
#     FAO-56 Eq. 53 implementation. The previous local formula omitted the
#     surface-resistance term, the latent-heat conversion and the soil heat
#     flux, and used a clear-sky radiation constant roughly 4x too small, so
#     wind dominated a term it should be a minority of.
#   - UNIT CHANGE: reference_et0() returns mm/hour instead of the previous
#     undefined "raw model units". The helpers below that scale it by area and
#     scaling_f therefore changed magnitude too; they are diagnostic only and
#     nothing in the irrigation pipeline consumes them.
#   - The local solar-geometry and radiation-proxy helpers were removed; the
#     equivalents now live in fao56.py.
#
# V3 changes vs V2:
#   - Plant size: 1-6 integer mapped to a canopy/pot area ratio
#     (canopy_ratio_from_size). The previous dual-source split is dropped
#     because it produced negative bare-soil areas when plant_area > soil_area.
#   - transpiration_rate uses single-coefficient FAO-56:
#         T = kc * canopy_ratio * ET0 * soil_area

import logging
import os
import json

from fao56 import et0_hourly

# --- defaults (override per call / from config) ---
soil_area = 0.0314              # m², ~20 cm pot footprint
DEFAULT_SIZE = 3                # 1-6 plant size index (see canopy_ratio_from_size)
DEFAULT_KC = 0.5                # FAO crop coefficient — initial-stage / per unit canopy
DEFAULT_ELEVATION_M = 0.0       # site elevation; raises clear-sky radiation (Eq. 37)
DEFAULT_WIND_HEIGHT_M = 10.0    # OpenWeatherMap reports wind at 10 m

DEFAULT_CONFIG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "config.json")


def canopy_ratio_from_size(size):
    """Map the 1-6 size index to a canopy-to-pot area ratio.
        1 -> 0.5  (plant smaller than pot, e.g. seedling)
        3 -> 1.9  (slightly overhangs pot - default)
        6 -> 4.0  (overgrown, e.g. mid-summer tomato)
    """
    s = max(1, min(6, int(size)))
    return 0.5 + (s - 1) * 0.7


def reference_et0(wind_ms, temp, humidity, pressure, cloud_cover, when_utc,
                  lat_deg, lon_deg, elevation_m=DEFAULT_ELEVATION_M,
                  wind_height_m=DEFAULT_WIND_HEIGHT_M):
    """FAO-56 hourly reference evapotranspiration, mm per hour.

    Thin wrapper over fao56.et0_hourly() so existing call sites keep working.
    `pressure` is kPa, `when_utc` the midpoint of the hour.
    """
    return et0_hourly(temp, humidity, wind_ms, pressure, cloud_cover, when_utc,
                      lat_deg, lon_deg, elevation_m=elevation_m,
                      wind_height_m=wind_height_m)["et0"]


def soil_evaporation_rate(wind_ms, temp, humidity, pressure, cloud_cover, area,
                          when_utc, lat_deg, lon_deg, scaling_f=2250):
    """Bare-soil evaporation over `area` m² — kept for backwards compatibility.

    For the realistic per-pot loss with a plant present, use total_water_loss().
    """
    et0 = reference_et0(wind_ms, temp, humidity, pressure, cloud_cover,
                        when_utc, lat_deg, lon_deg)
    return et0 * area * scaling_f


def transpiration_rate(wind_ms, temp, humidity, pressure, cloud_cover, soil_area,
                       size, when_utc, lat_deg, lon_deg, kc=DEFAULT_KC, scaling_f=2250):
    """Plant transpiration only.

    Single-coefficient FAO-56:  T = kc * canopy_ratio * ET0 * soil_area
    canopy_ratio comes from the 1-6 size index. Drops the broken dual-source
    split that produced negative bare-soil areas when plant_area > soil_area.
    """
    canopy_ratio = canopy_ratio_from_size(size)
    et0 = reference_et0(wind_ms, temp, humidity, pressure, cloud_cover,
                        when_utc, lat_deg, lon_deg)
    return kc * canopy_ratio * et0 * soil_area * scaling_f


def total_water_loss(wind_ms, temp, humidity, pressure, cloud_cover, soil_area,
                     size, when_utc, lat_deg, lon_deg, kc=DEFAULT_KC, scaling_f=2250):
    """Full pot water loss = bare-soil evap on the uncovered fraction + plant transpiration.

    Once the canopy covers the pot (canopy_ratio >= 1) the bare fraction is 0
    and the result is pure transpiration. This is the irrigation-relevant
    quantity — how much water the pot lost over the period.
    """
    canopy_ratio = canopy_ratio_from_size(size)
    bare_fraction = max(0.0, 1.0 - min(canopy_ratio, 1.0))
    et0 = reference_et0(wind_ms, temp, humidity, pressure, cloud_cover,
                        when_utc, lat_deg, lon_deg)
    soil_evap = et0 * soil_area * bare_fraction
    transp = kc * canopy_ratio * et0 * soil_area
    return (soil_evap + transp) * scaling_f


# ---------------------------------------------------------------------------
# Below: forecast wiring kept compatible with the V2 main(), now passing
# timestamp + lat/lon through to the new radiation gate.

def setup_logger():
    logging.basicConfig(filename='water_estimator.log', filemode='a',
                        format='%(asctime)s - %(name)s - %(levelname)s - %(message)s',
                        level=logging.INFO)
    return logging.getLogger(__name__)


def request_data(lat, lon, key):
    import requests

    URL = "https://api.openweathermap.org/data/2.5/forecast"
    params = {"lat": lat, "lon": lon, "appid": key, "units": "metric"}
    response = requests.get(URL, params=params)
    if response.status_code == 200:
        return response.json()
    print("Error in the HTTP request")
    return None


def prepare_data(response):
    import pandas as pd

    forecast_list = response.get('list', [])
    df = pd.json_normalize(forecast_list)
    rename_map = {
        'main.temp': 'temp',
        'main.humidity': 'humidity',
        'main.pressure': 'pressure',
        'wind.speed': 'wind_speed',
        'wind.gust': 'wind_gust',
        'clouds.all': 'cloud_cover',
    }
    df = df.rename(columns={k: v for k, v in rename_map.items() if k in df.columns})
    if 'wind_gust' not in df.columns:
        df['wind_gust'] = df['wind_speed']
    df["pressure"] = df["pressure"] / 10  # hPa -> kPa
    df["dt_utc"] = pd.to_datetime(df["dt"], unit="s", utc=True).dt.tz_convert(None)
    return df


def main():
    logger = setup_logger()
    try:
        with open(DEFAULT_CONFIG_PATH) as f:
            config = json.load(f)
        lat = float(config["lat"])
        lon = float(config["lon"])
        size = int(config.get("size", DEFAULT_SIZE))
        kc = float(config.get("kc", DEFAULT_KC))

        openweather_data = request_data(config["lat"], config["lon"], config["weatherAPI"])
        weather_df = prepare_data(openweather_data)

        weather_df['total_loss'] = weather_df.apply(
            lambda row: total_water_loss(row['wind_gust'], row['temp'], row['humidity'],
                                         row['pressure'], row['cloud_cover'], soil_area,
                                         size, row['dt_utc'].to_pydatetime(), lat, lon, kc=kc),
            axis=1)
        # 24h horizon = 8 forecast blocks of 3h each
        total = weather_df['total_loss'][:8].sum()
        logger.info(f"Estimated 24h water loss: {total:.2f} model units")

    except Exception as e:
        logger.error("An error occurred:", exc_info=True)
        print("An error occurred:", str(e))


if __name__ == "__main__":
    main()
