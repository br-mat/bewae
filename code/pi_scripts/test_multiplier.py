#!/usr/bin/env python3
"""Tests for the V4 evapotranspiration model and the weather multiplier.

Standard library only - no network, no InfluxDB, no API key. Run with:

    python -m unittest test_multiplier -v
    python test_multiplier.py
"""

import unittest
from datetime import datetime, timedelta, timezone
from types import SimpleNamespace
from unittest.mock import patch

import calculate_weather_multiplier as cwm
import weather_utils
from fao56 import et0_hourly

# FAO-56 Example 19: N'Diaye, Senegal, 16 deg 13' N, 1 October.
NDIAYE = dict(lat_deg=16.217, lon_deg=-16.25, elevation_m=8.0,
              wind_height_m=2.0)
PRESSURE_KPA = 101.3


def _block(when, temp=25.0, humidity=50.0, wind=2.0, cloud=0.0,
           rain_3h=0.0, pop=1.0, pressure_hpa=1013.0):
    """One forecast block in the shape fetch_forecast_blocks_from_influx returns."""
    return {"time": when, "temp": temp, "humidity": humidity,
            "wind_speed": wind, "cloud_cover": cloud, "pressure": pressure_hpa,
            "rain_3h": rain_3h, "pop": pop}


def _day(**kwargs):
    """Eight 3-hour blocks covering 24 h from midnight UTC."""
    return [_block(datetime(2026, 7, 15, h, 30), **kwargs)
            for h in range(1, 24, 3)]


BASE_CONFIG = {"et0_reference_mm_day": 4.6, "rain_mode": "balance",
               "elevation_m": 353.0, "wind_height_m": 10.0}
LAT, LON = 47.07, 15.44


class TestPublishedExample(unittest.TestCase):
    """The only external ground truth available: FAO-56's own worked example."""

    def test_daytime(self):
        # 14:00-15:00, T=38 C, RH=52%, u2=3.3 m/s, Rs=2.450 -> 0.63 mm/h
        result = et0_hourly(38.0, 52.0, 3.3, PRESSURE_KPA, 0.0,
                            datetime(2026, 10, 1, 14, 30), rs_override=2.450,
                            **NDIAYE)
        self.assertAlmostEqual(result["et0"], 0.63, delta=0.02)

    def test_nighttime(self):
        # 02:00-03:00, T=28 C, RH=90%, u2=1.9 m/s, Rs=0 -> 0.00 mm/h
        result = et0_hourly(28.0, 90.0, 1.9, PRESSURE_KPA, 0.0,
                            datetime(2026, 10, 1, 2, 30), rs_override=0.0,
                            **NDIAYE)
        self.assertAlmostEqual(result["et0"], 0.00, delta=0.02)


class TestEt0Behaviour(unittest.TestCase):

    def _noon(self, **kwargs):
        args = dict(temp_c=30.0, rh_pct=40.0, wind_ms=2.0,
                    pressure_kpa=97.0, cloud_pct=0.0)
        args.update(kwargs)
        return et0_hourly(args["temp_c"], args["rh_pct"], args["wind_ms"],
                          args["pressure_kpa"], args["cloud_pct"],
                          datetime(2026, 7, 15, 11, 30), LAT, LON,
                          elevation_m=353.0)["et0"]

    def test_rises_with_temperature(self):
        values = [self._noon(temp_c=t) for t in (10, 20, 30, 40)]
        self.assertEqual(values, sorted(values))

    def test_falls_with_cloud(self):
        values = [self._noon(cloud_pct=c) for c in (0, 40, 80, 100)]
        self.assertEqual(values, sorted(values, reverse=True))

    def test_radiation_dominates_a_clear_summer_noon(self):
        # FAO-56 expects roughly 70-80 % of a temperate summer noon to be the
        # radiation term. The V3 model failed here: wind outranked heat.
        r = et0_hourly(30.0, 40.0, 2.0, 97.0, 0.0,
                       datetime(2026, 7, 15, 11, 30), LAT, LON,
                       elevation_m=353.0)
        share = r["rad_term"] / r["et0"]
        self.assertGreater(share, 0.6)

    def test_night_is_never_negative(self):
        value = self._noon()  # warm-up call, keeps the helper honest
        self.assertGreater(value, 0.0)
        night = et0_hourly(12.0, 95.0, 1.0, 97.0, 100.0,
                           datetime(2026, 1, 15, 2, 30), LAT, LON,
                           elevation_m=353.0)["et0"]
        self.assertGreaterEqual(night, 0.0)

    def test_extremes_stay_finite(self):
        for temp, rh, wind, cloud in ((45.0, 5.0, 0.0, 0.0),
                                      (-15.0, 100.0, 25.0, 100.0),
                                      (20.0, 100.0, 0.0, 50.0)):
            value = et0_hourly(temp, rh, wind, 97.0, cloud,
                               datetime(2026, 7, 15, 11, 30), LAT, LON,
                               elevation_m=353.0)["et0"]
            self.assertTrue(0.0 <= value < 10.0, f"{temp}/{rh}/{wind}: {value}")


class TestComputeFactors(unittest.TestCase):

    def test_dry_day_produces_positive_demand(self):
        factors = cwm.compute_factors(_day(temp=30.0), BASE_CONFIG, LAT, LON)
        self.assertGreater(factors["et0_mm"], 0.0)
        self.assertEqual(factors["demand_mm"], factors["et0_mm"])
        self.assertAlmostEqual(
            factors["weather_factor"],
            factors["et0_mm"] / BASE_CONFIG["et0_reference_mm_day"])

    def test_balance_mode_subtracts_rain(self):
        dry = cwm.compute_factors(_day(temp=20.0), BASE_CONFIG, LAT, LON)
        wet = cwm.compute_factors(_day(temp=20.0, rain_3h=1.0), BASE_CONFIG,
                                  LAT, LON)
        self.assertAlmostEqual(wet["effective_rain_mm"], 8.0)
        self.assertLess(wet["demand_mm"], dry["demand_mm"])
        # the dry factor ignores rain, so roofed groups are unaffected
        self.assertAlmostEqual(wet["weather_factor_dry"],
                               dry["weather_factor_dry"])

    def test_heavy_rain_zeroes_demand_but_not_the_dry_factor(self):
        factors = cwm.compute_factors(_day(temp=18.0, rain_3h=10.0),
                                      BASE_CONFIG, LAT, LON)
        self.assertEqual(factors["demand_mm"], 0.0)
        self.assertEqual(factors["weather_factor"], 0.0)
        self.assertGreater(factors["weather_factor_dry"], 0.0)

    def test_factor_mode_uses_the_thresholds(self):
        config = dict(BASE_CONFIG, rain_mode="factor",
                      rain_threshold_mm=5.0, rain_hard_cutoff_mm=15.0)
        blocks = _day(temp=20.0, rain_3h=2.5)  # 20 mm total, over the cutoff
        factors = cwm.compute_factors(blocks, config, LAT, LON)
        self.assertEqual(factors["rain_factor"], 0.0)
        self.assertEqual(factors["demand_mm"], 0.0)

    def test_pop_weights_the_rain(self):
        certain = cwm.compute_factors(_day(rain_3h=1.0, pop=1.0),
                                      BASE_CONFIG, LAT, LON)
        unlikely = cwm.compute_factors(_day(rain_3h=1.0, pop=0.0),
                                       BASE_CONFIG, LAT, LON)
        self.assertAlmostEqual(certain["effective_rain_mm"], 8.0)
        self.assertAlmostEqual(unlikely["effective_rain_mm"], 4.0)

    def test_rejects_empty_blocks(self):
        with self.assertRaises(ValueError):
            cwm.compute_factors([], BASE_CONFIG, LAT, LON)

    def test_rejects_short_gapped_and_duplicate_forecasts(self):
        day = _day()
        gapped = day[:4] + [dict(block, time=block["time"] + timedelta(hours=3))
                            for block in day[4:]]
        duplicate = day[:4] + [day[3]] + day[5:]
        for blocks in (day[:-1], gapped, duplicate):
            with self.subTest(blocks=blocks), self.assertRaises(ValueError):
                cwm.compute_factors(blocks, BASE_CONFIG, LAT, LON)

    def test_rejects_bad_reference(self):
        for bad in (0, -1.0):
            with self.assertRaises(ValueError):
                cwm.compute_factors(_day(), dict(BASE_CONFIG,
                                                 et0_reference_mm_day=bad),
                                    LAT, LON)

    def test_rejects_unknown_rain_mode(self):
        with self.assertRaises(ValueError):
            cwm.compute_factors(_day(), dict(BASE_CONFIG, rain_mode="nope"),
                                LAT, LON)


class TestApplyMultipliers(unittest.TestCase):

    CONFIG = {"garden": {"plantConfig": {
        "0": {"pn": "Exposed", "pls": 100},
        "1": {"pn": "Roofed", "pls": 100, "ignore_rain": True},
        "2": {"pn": "HalfGrown", "pls": 50},
        "3": {"pn": "NoPls"},
        "4": {"pn": "Disabled", "pls": 0},
        "checksum": "not-a-group",
    }}}

    def _run(self, weather=1.0, dry=1.5, maximum=2.0):
        return cwm.apply_multipliers_to_config(self.CONFIG, weather, dry,
                                               maximum)

    def test_ignore_rain_groups_use_the_dry_factor(self):
        results, _ = self._run()
        self.assertEqual(results["Exposed"], 1.0)
        self.assertEqual(results["Roofed"], 1.5)

    def test_pls_scales_and_defaults_to_100(self):
        results, _ = self._run()
        self.assertEqual(results["HalfGrown"], 0.5)
        self.assertEqual(results["NoPls"], 1.0)
        self.assertEqual(results["Disabled"], 0.0)

    def test_clamped_at_multiplier_max(self):
        results, _ = self._run(weather=5.0, dry=5.0, maximum=2.0)
        self.assertEqual(results["Exposed"], 2.0)

    def test_checksum_is_not_treated_as_a_group(self):
        _, updates = self._run()
        self.assertNotIn("checksum", updates["garden"])
        self.assertEqual(len(updates["garden"]), 5)


class TestForecastCoverageFallback(unittest.TestCase):
    def test_rejects_a_missing_first_block(self):
        now = datetime(2026, 7, 15, 0, tzinfo=timezone.utc)
        records = [SimpleNamespace(values={"_time": now + timedelta(hours=hour)})
                   for hour in range(6, 30, 3)]
        config = {"db_org": "", "server": "", "port": "", "bucket_env_forecast": "",
                  "db_token_env_forecast": ""}
        with patch.object(weather_utils, "InfluxDBClient") as influx, \
                patch.object(weather_utils.time, "time", return_value=now.timestamp()):
            influx.return_value.query_api.return_value.query.return_value = [
                SimpleNamespace(records=records)]
            with self.assertRaisesRegex(ValueError, "first forecast block"):
                weather_utils.fetch_forecast_blocks_from_influx(config)

    def test_incomplete_forecast_posts_fallback_only_in_live_mode(self):
        config = dict(BASE_CONFIG, lat=LAT, lon=LON, nodered_url="http://fixture")
        irrigation = {"garden": {"plantConfig": {"0": {"pn": "Rose"}}}}
        for dry_run in (False, True):
            with self.subTest(dry_run=dry_run), \
                    patch.object(cwm, "load_config", return_value=config), \
                    patch.object(cwm, "fetch_forecast_blocks_from_influx", return_value=_day()[:-1]), \
                    patch.object(cwm, "load_irrigation_config_http", return_value=irrigation), \
                    patch.object(cwm, "save_wm_http") as save, \
                    patch.object(cwm, "publish_to_influxdb") as publish, \
                    self.assertLogs(cwm.logger, level="ERROR"), \
                    self.assertRaises(SystemExit) as exited:
                cwm.main(dry_run=dry_run)
            self.assertEqual(exited.exception.code, 1)
            publish.assert_not_called()
            if dry_run:
                save.assert_not_called()
            else:
                save.assert_called_once_with("http://fixture", {"garden": {"0": 1.0}})


if __name__ == "__main__":
    unittest.main(verbosity=2)
