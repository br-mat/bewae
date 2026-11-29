# bewae — Configuration Reference

This document covers the manual configuration of the bewae system. Under normal use, all settings are managed through the [web config page](README.md#web-configuration). This reference is for direct file editing, debugging, or initial setup.

---

## Config Files on the ESP32 (SPIFFS)

The ESP32 stores its configuration in the internal flash filesystem (SPIFFS). Files are located in `code/esp_32ard_bewae/data/` and uploaded via PlatformIO → **Upload Filesystem Image**.

| File | Purpose |
|---|---|
| `deviceConfig.Json` | System switches and device name |
| `plantConfig.Json` | Irrigation groups and schedules |
| `sensorConfig.Json` | Sensor definitions |
| `running.Json` | Runtime state (managed automatically) |

The ESP32 polls the Raspberry Pi on each wake, including while the master switch is off. It refreshes its local configuration before evaluating the switches or accepting a Water Now request.

Before each pulse, the ESP32 commits the group's remaining duty to `running.Json`. A failed write skips the pulse. After a reset, the device resumes from the saved remainder, so a pulse interrupted by power loss may deliver less water than requested.

---

## deviceConfig.Json

Controls the device identity and system switches.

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
| `dn` | string | Device name — must match the name configured in Node-RED |
| `main` | bool | Master switch — enables/disables the entire system |
| `irig` | bool | Irrigation switch — enables/disables watering |
| `mssr` | bool | Datalogging switch — enables/disables sensor measurements |
| `dmmy` | bool | Placeholder switch (unused) |

---

## plantConfig.Json

Defines irrigation groups. Keep each numeric group key stable so pending Water Now requests and saved runtime duty stay associated with the same group.

```json
{
  "0": {
    "pn": "Tomatoes",
    "ps": 1,
    "pp": [0, 5],
    "pw": 20,
    "wt": 262208,
    "pls": 2,
    "pts": 1.5,
    "kc": 1.05,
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
| `pw` | int | Watering duration in seconds per cycle |
| `wt` | int | Timetable — 24-bit integer, each bit is one hour (bit 0 = midnight) |
| `pls` | int | Plant size (informational, used for ET scaling) |
| `pts` | float | Pot size (informational, used for ET scaling) |
| `kc` | float | Crop coefficient (FAO-56) — scales ET per plant type (tomatoes ~1.05, herbs ~0.7) |
| `ignore_rain` | bool | If true, rain forecast does not reduce `wm` for this group |
| `moisture_sensor` | string | InfluxDB field name of the moisture sensor for this group (`"none"` to disable) |
| `wm` | float | Weather multiplier — Pi-computed, range 0.0–2.0. Actual watering time = `pw × wm` |

### Timetable examples

```
Hour:       23 22 21 20 19 18 17 16 15 14 13 12 11 10  9  8  7  6  5  4  3  2  1  0
Bit:        23 22 21 20 19 18 17 16 15 14 13 12 11 10  9  8  7  6  5  4  3  2  1  0

Water at 6:00 and 18:00  →  0b000000001000000001000000  =  262208
Water at 8:00 only       →  0b000000000000000100000000  =  256
```

The script `code/pi_scripts/hourlisttoBIN.py` can convert a list of hours to the correct integer value.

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

When both `hl` and `ll` are non-zero, the output is a percentage between 0–100.
Capacitive soil sensors read *higher* raw values when dry, which is why `hl`
(dry) maps to 0% and `ll` (wet) maps to 100%.

`ll` must be smaller than `hl`. An inverted pair is rejected and the reading is
dropped — `constrain()` would otherwise pin every measurement to `ll` and the
sensor would look alive but frozen.

### Sensor modes

| Mode | Description |
|---|---|
| `bmetemp` | BME280 temperature |
| `bmehum` | BME280 humidity |
| `bmepress` | BME280 pressure |
| `soiltemp` | DS18B20 soil temperature (1-Wire) |
| `analog` | Direct read of a board-supported ADC input (`sp` = GPIO number) |
| `vanalog` | **Legacy.** MUX channel read, only implemented on the old `Helper_config1_Board1v3838` board. Board 5 has no MUX — pin expansion is done with the shift register and the sensor slots are fixed, so use `analog`. On a board without a MUX the firmware logs an error and drops the reading rather than publishing a fake 0. |

The Board 5 schematic connects GPIO18 to the LDR circuit. GPIO18 is digital-only on the ESP32, so an `analog` sensor configured on that pin is skipped. [Board 5 schematic](fzz-layout/bewae3_3_board5v5_final.fzz) · [ESP32 pin capabilities](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html#gpio-summary)

---

## Virtual Pins (vpins)

Virtual pins are logical output channels. The selected board maps them to its hardware. Board 5v5 and Board 1v3838 support channels 0–15 through shift registers. The [direct GPIO example](docs/custom-board-profile.md) uses four GPIO-backed channels. Use only channels connected to valve or pump drivers on your hardware. One unsupported channel disables the entire group.

Groups can share an output such as a pump. Each pulse starts only after every output in the group has been off for at least the greater of `SOLENOID_COOLDOWN` and `DRIVER_COOLDOWN`. The same minimum applies from startup.

---

## connection.h — Network & Service Settings

Edit `src/connection.h` to set credentials. Values in the template can also be set via `platformio.ini` build flags. Existing headers that define `ssid` still work.

```cpp
#define BEWAE_WIFI_SSID "your-wifi-ssid"
#define wifi_password  "your-wifi-password"
#define SERVER         "192.168.1.x"     // Raspberry Pi IP
#define NODERED_PORT   1880              // Node-RED port
#define WEB_PREFIX     "/bewae/get-config"

#define NTP_Server     "at.pool.ntp.org"

#define INFLUXDB_URL   "http://192.168.1.x:8086"
#define INFLUXDB_DB_NAME "your-bucket"
#define INFLUXDB_TOKEN "your-token"
#define INFLUXDB_ORG   "your-org"

#define DEVICE_NAME    "MyDevice"        // must match dn in deviceConfig.Json
```

---

## config.h — Firmware Constants

Key constants in `src/config.h` that affect system behaviour:

| Constant | Default | Description |
|---|---|---|
| `HW_BOARD` | `Helper_config1_Board5v5` | Hardware class — select your PCB variant |
| `max_groups` | `32` | Maximum number of irrigation groups |
| `max_active_time_sec` | `50` | Hard limit for solenoid on-time (seconds) |
| `measure_intervall` | `600000` | Sensor measurement interval (ms, default 10 min) |
| `SOLENOID_COOLDOWN` | `30000` | Minimum time between valve activations (ms) |
| `DRIVER_COOLDOWN` | `50000` | Minimum time between driver activations (ms) |
| `INVERT_SHIFTOUT` | `true` | Active-low polarity for the two shift-register boards |
| `PUBDATA` | `true` | Enable InfluxDB publishing |
| `DEBUG` | `1` | Enable serial debug output |

---

## Pi Scripts — monitoring_config.JSON

See [`code/pi_scripts/Readme.md`](code/pi_scripts/Readme.md) for the full field reference and cron setup.
