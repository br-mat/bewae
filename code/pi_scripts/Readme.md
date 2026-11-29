# Raspberry Pi scripts

| Script | Task | Default schedule |
| --- | --- | --- |
| `store_weather_forecast.py` | Store OpenWeatherMap forecasts in InfluxDB. | Every three hours at minute 10 |
| `calculate_weather_multiplier.py` | Calculate per-zone adjustments and send them to Node-RED. | 06:00 daily |
| `check_soil_moisture.py` | Set a zone’s adjustment to zero when at least two valid recent readings exceed the wet threshold. | 06:05 daily |

## Configuration - `config.json`

On the Pi, copy [config.template.json](config.template.json) to `config.json` and set local values. Install `requests` and `influxdb-client` in the Python environment used by the jobs. Use [bewae.cron.template](bewae.cron.template) with `crontab -e`, adjusting the script and Python paths as needed. Run the soil check after the multiplier, and schedule both before the first watering window.

| Field | Purpose |
| --- | --- |
| `db_org`, `server`, `port` | InfluxDB 2.x connection. |
| `bucket`, `db_token` | Irrigation diagnostics and sensor reads, typically in `bewae`. |
| `bucket_env_forecast`, `db_token_env_forecast` | Forecast bucket and token, typically `environment_forecast`. The collector writes and the multiplier reads. |
| `weatherAPI`, `lat`, `lon` | OpenWeatherMap API key and coordinates. |
| `location`, `forecast_location`, `forecast_source` | Location for diagnostics and the tags used to select forecast rows. |
| `forecast_max_age_hours` | Maximum hours since the forecast was issued (default 4). |
| `nodered_url` | Node-RED base URL for reading config and updating `wm`. |
| `elevation_m`, `wind_height_m` | Site elevation and wind measurement height for evapotranspiration. |
| `et0_reference_mm_day` | Reference daily evapotranspiration for the base watering time. |
| `rain_mode` | `balance` subtracts effective rain from demand. `factor` applies a linear rain reduction. |
| `rain_threshold_mm`, `rain_hard_cutoff_mm` | In `factor` mode, rain at either threshold gives zero demand. A cutoff of 0 disables the hard cutoff. |
| `multiplier_max` | Maximum computed multiplier. |
| `wet_threshold`, `sensor_measurement` | Wet-soil threshold (default 75%) and InfluxDB measurement for linked sensors. |

Run `calculate_weather_multiplier.py --dry-run` to inspect the adjustment without posting it. Job output is recorded in the cron log.

## Adjustment calculation

The multiplier reads eight consecutive three-hour forecast blocks, starting within three hours of the query. `weather_forecast` rows use the forecast target time, `location` and `source` tags, and an `issued_at_unix` field. The calculation uses temperature, humidity, pressure, wind speed, cloud cover, rain, and precipitation probability. If coverage fails, a live run that has loaded its irrigation config attempts to post a fallback multiplier of 1.0 and exits with an error.

The script sums FAO-56 reference evapotranspiration over 24 hours. In the default `balance` mode it subtracts effective rain, weighted by precipitation probability. Groups marked `ignore_rain` use the demand before subtracting rain.

```text
wm = clamp(demand_mm / et0_reference_mm_day × pls / 100, 0, multiplier_max)
```

The ESP32 applies `wm` to the base time of each scheduled run. For zone settings and sensor linking, see the [configuration reference](../../MANUAL_CONFIGURATION.md#plantconfigjson).

## Utilities

[hourlisttoBIN.py](hourlisttoBIN.py) converts hours to a schedule bitmask. [old-config-to-JSON.py](old-config-to-JSON.py) migrates legacy config. [store_weather_data.py](store_weather_data.py) and [estimate_water_loss.py](estimate_water_loss.py) are older standalone scripts.
