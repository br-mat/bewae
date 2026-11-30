# bewae — Configuration Reference

Fields for setup and troubleshooting. Use the [web configuration page](README.md#web-configuration) for routine edits.

---

## Config Files on the ESP32 (SPIFFS)

The ESP32 stores its configuration in the internal flash filesystem (SPIFFS). Files are located in `code/esp_32ard_bewae/data/` and uploaded via PlatformIO → **Upload Filesystem Image**.

| File | Purpose |
|---|---|
| `deviceConfig.Json` | System switches and device name |
| `plantConfig.Json` | Irrigation groups and schedules |
| `sensorConfig.Json` | Sensor definitions |
| `running.Json` | Watering marker (managed automatically, see below) |

The flash uses the `min_spiffs.csv` partition table: two 1.875 MB app slots and a 128 KB SPIFFS. SPIFFS sits at a different offset than with the old default table. After the first flash with this layout, the board has no cached configuration until you run `uploadfs` or the first config sync from Node-RED completes.

The ESP32 polls the Raspberry Pi on each wake, including while the master switch is off. It refreshes its local configuration before evaluating the switches or accepting a manual watering request.

Node-RED’s full config is keyed by device ID. Each entry contains `deviceConfig`, `plantConfig`, and `sensorConfig`. Node-RED manages `_ts` and `overrideConfig`.

`running.Json` holds only a small marker, for example `{"v":2,"sched":{"h":13,"d":30},"open":true}`. `sched` is the last scheduled hour that was evaluated (hour `h` on day `d` of the month), and `open` says whether a watering cycle is running. The file is written at most twice per cycle. The remaining duty is not saved.

After a restart during a cycle, the device cancels the rest of that cycle and logs the reset reason (brownout, power-on and so on). Nothing resumes. A scheduled hour is never watered twice, also across reboots. A `running.Json` in the old format, or a damaged one, counts as unreadable. That skips scheduled watering once, for the first hour with a valid clock and the hour either side of it, because the first reading may be an hour off. If the marker cannot be written, the scheduled run is held back and retried at the next wake while its hour lasts. It never waters without the marker.

---

## deviceConfig.Json

Controls the display name and system switches. The server key must match the firmware’s `DEVICE_NAME`.

```json
{
  "dn": "MyDevice",
  "main": 1,
  "irig": 1,
  "mssr": 1,
  "dmmy": 0
}
```

| Field | Type | Description |
|---|---|---|
| `dn` | string | Display name shown in the device selector. |
| `main` | bool | Master switch for watering and measurements. Config sync continues while it is off. |
| `irig` | bool | Irrigation switch — enables/disables watering |
| `mssr` | bool | Datalogging switch — enables/disables sensor measurements |
| `dmmy` | bool | Placeholder switch (unused) |

---

## plantConfig.Json

Defines irrigation groups. Keep each numeric group key stable so pending manual watering requests stay associated with the same group.

```json
{
  "0": {
    "pn": "Tomatoes",
    "ps": 1,
    "pp": [0, 5],
    "pw": 20,
    "wt": 262208,
    "pls": 100,
    "pts": 1.5,
    "ignore_rain": false,
    "moisture_sensor": "moisture",
    "wm": 1.0
  }
}
```

| Field | Type | Description |
|---|---|---|
| `pn` | string | Group name |
| `ps` | bool | Active state — 1 to include in watering cycles |
| `pp` | array | Virtual pin numbers mapped to valve/pump outputs. Every pin must be supported by the selected board driver. |
| `pw` | int | Base duration in seconds per scheduled run at a 1.0× adjustment. Set this per zone to account for outlet flow and how much water the zone needs. |
| `wt` | int | Timetable — 24-bit integer, each bit is one hour (bit 0 = midnight) |
| `pls` | int | Demand scale (0–100%). Start at 100 and lower it for a zone that needs less than its usual watering amount, such as young plants. |
| `pts` | float | Pot size recorded for reference. Use `pw` and `pls` to tune duration. |
| `kc` | float | Legacy crop coefficient. The current Pi multiplier ignores this field. |
| `ignore_rain` | bool | If true, rain forecast does not reduce `wm` for this group |
| `moisture_sensor` | string | Optional InfluxDB field name of the calibrated moisture sensor. Leave blank for forecast-only watering. |
| `wm` | float | Pi-computed adjustment for forecast demand, rain exposure, and `pls`. The ESP32 applies `pw × wm` to scheduled runs, with an effective multiplier range of 0.0–2.0. |

For a linked soil sensor, set `wet_threshold` in the [Pi script configuration](code/pi_scripts/Readme.md#configuration---configjson). The default is 75%. Two recent valid readings above the threshold set `wm` to 0.

### Manual requests and duty

A group has one manual request at a time. A second request waits on the server until the first has been used up. Scheduled duty never stacks: a new scheduled run replaces the remaining scheduled duty if it is larger. Manual seconds add on top of the scheduled duty. The total per group is capped at 300 s, and the seconds above the cap are dropped and logged. A pulse takes the manual part first.

Config changes apply during a cycle. A group that is deleted, set inactive, given different outputs or made invalid loses its remaining duty. A changed `pw` applies from the next scheduled run.

### Timetable examples

Add `1 << hour` for each selected hour. At 06:00 and 18:00, `wt` is `262208`. At 08:00 only, it is `256`. Use [hourlisttoBIN.py](code/pi_scripts/hourlisttoBIN.py) to convert a list of hours.

---

## sensorConfig.Json

Defines sensor measurement points. Each key is a numeric sensor index.

```json
{
  "0": { "sn": "bme280",    "sf": "temperature", "sm": "bmetemp",  "sp": 0,  "hl": 0, "ll": 0, "ss": 1 },
  "1": { "sn": "bme280",    "sf": "humidity",    "sm": "bmehum",   "sp": 0,  "hl": 0, "ll": 0, "ss": 1 },
  "2": { "sn": "bme280",    "sf": "pressure",    "sm": "bmepress", "sp": 0,  "hl": 0, "ll": 0, "ss": 1 },
  "3": { "sn": "SoilTemp",  "sf": "soiltemp",    "sm": "soiltemp", "sp": 0,  "hl": 0, "ll": 0, "ss": 1 },
  "4": { "sn": "Soil",      "sf": "moisture",    "sm": "analog",   "sp": 34, "hl": 600, "ll": 250, "ss": 1 }
}
```

| Field | Type | Description |
|---|---|---|
| `sn` | string | Sensor name |
| `sf` | string | InfluxDB field name — what gets stored |
| `sm` | string | Sensor mode — how the firmware reads the hardware (see table below) |
| `sp` | int | GPIO pin number to read (`analog` mode) |
| `hl` | int | Raw value mapped to **0%** — the dry end for capacitive soil sensors |
| `ll` | int | Raw value mapped to **100%** — the wet end for capacitive soil sensors |
| `ss` | bool | Sensor active — 0 disables this measurement point |

When both limits are nonzero, the firmware maps the reading to 0–100%. Keep the wet value `ll` below the dry value `hl`. The firmware drops readings with inverted calibration.

### Sensor modes

| Mode | Description |
|---|---|
| `bmetemp` | BME280 temperature |
| `bmehum` | BME280 humidity |
| `bmepress` | BME280 pressure |
| `soiltemp` | DS18B20 soil temperature (1-Wire) |
| `analog` | Direct read of a board-supported ADC input (`sp` = GPIO number) |
| `vanalog` | MUX channel read on legacy Board 1v3838. Unsupported boards drop the reading. |

The Board 5 schematic connects GPIO18 to the LDR circuit. GPIO18 is digital-only on the ESP32, so an `analog` sensor configured on that pin is skipped. [Board 5 schematic](fzz-layout/bewae3_3_board5v5_final.fzz) · [ESP32 pin capabilities](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html#gpio-summary)

---

## Virtual Pins (vpins)

Virtual pins are logical output channels. Board 5v5 and the legacy Board 1v3838 profile map channels 0–15 through shift registers. The [direct GPIO example](docs/custom-board-profile.md) uses four GPIO-backed channels. Use only channels connected to valve or pump drivers on your hardware. One unsupported channel disables the entire group.

Groups can share an output such as a pump. Each pulse starts only after every output in the group has been off for at least the greater of `SOLENOID_COOLDOWN` and `DRIVER_COOLDOWN`. The same minimum applies from startup.

---

## connection.h — Network & Service Settings

Copy [connection.template.h](code/esp_32ard_bewae/src/connection.template.h) to the gitignored `src/connection.h`. Set Wi-Fi, service endpoints, and `DEVICE_NAME`, which must match the server’s device key. Values in the template can also be set with PlatformIO build flags. Existing headers that define `ssid` still work.

---

## config.h — Firmware Constants

Key constants in `src/config.h` that affect system behaviour:

| Constant | Default | Description |
|---|---|---|
| `HW_BOARD` | `Helper_config1_Board5v5` | Board class selected by the [PlatformIO environment](README.md#1-esp32-firmware) |
| `max_groups` | `32` | Maximum number of irrigation groups |
| `max_active_time_sec` | `50` | Hard limit for solenoid on-time (seconds) |
| `measure_intervall` | `600000` | Sensor measurement interval (ms, default 10 min) |
| `SOLENOID_COOLDOWN` | `30000` | Minimum time between valve activations (ms) |
| `DRIVER_COOLDOWN` | `50000` | Minimum time between driver activations (ms) |
| `STALL_TIMEOUT_MS` | `1800000` | Water owed with no pulse for this long cancels the cycle (ms, 30 min) |
| `MEASURE_TOLERANCE_MS` | `2000` | A wake this much before the measurement interval still measures (ms) |
| `SLEEP_FLOOR_MS` | `1000` | Shortest sleep between two wakes (ms) |
| `SHORT_SLEEP_MS` | `0` | Sleeps up to this length keep Wi-Fi on (ms). 0 switches Wi-Fi off for every sleep: a connection kept across light sleep did not survive on the bench. |
| `LONG_SLEEP_MS` | `measure_intervall` | Longest sleep when no pulse is due (ms) |
| `INVERT_SHIFTOUT` | `true` | Active-low polarity for the two shift-register boards |
| `PUBDATA` | `true` | Enable InfluxDB publishing |
| `DEBUG` | `1` | Enable serial debug output |

---

## Pi Scripts — config.json

See [`code/pi_scripts/Readme.md`](code/pi_scripts/Readme.md) for the full field reference and cron setup.
