# bewae

Irrigation controller for a balcony garden. An ESP32 runs pumps and solenoid valves on hourly schedules for each zone and records sensor readings. A Raspberry Pi hosts the configuration page (Node-RED) and the database (InfluxDB). It can also run jobs that adjust each day's watering from a weather forecast and soil-moisture readings.

**Status:** work in progress. The Board 5v5 outputs, the RTC and the sensors have not yet been bench-tested with the current firmware. See [roadmap.md](roadmap.md).

## How it works

```text
Browser ── edit ──▶ Node-RED ◀── wm, daily ── Pi jobs ◀── OpenWeatherMap
                       │                       ▲   │
                config │                 reads │   │ forecast
             each wake ▼                       │   ▼
                     ESP32 ── readings ──▶   InfluxDB
```

- **Web page (Node-RED):** zones, schedules and sensors are edited here and stored per device.
- **ESP32:** wakes about every 10 minutes and fetches its configuration. It then waters the zones that are due and sends sensor readings and watering times to InfluxDB.
- **Pi jobs (optional):** store a weather forecast, and each morning calculate an adjustment factor `wm` for every zone.

## How watering is decided

**Zones and outputs.** A zone is a set of output channels that switch on together, usually its valve plus the shared pump. The channel numbers are logical. Each board maps them to its own driver pins ([output channels](MANUAL_CONFIGURATION.md#virtual-pins-vpins)).

**Schedule and base time.** Each zone has a list of hours and a base time in seconds. Set the base time to what the zone needs on an average warm day, for its pot size and outlet flow. A scheduled run lasts `base time × wm`. Without the Pi jobs, `wm` is 1.0.

**Weather adjustment.** At 06:00 a Pi job estimates how much water the plants will lose over the next 24 hours. It calculates the reference evapotranspiration (ET0) from the forecast temperature, humidity, wind and cloud cover, using the standard [FAO-56](https://www.fao.org/4/x0490e/x0490e00.htm) method. ET0 is the evaporation plus transpiration of a reference grass surface, in mm per day. The job subtracts the forecast rain, weighted by its probability, and divides the result by the ET0 that the base time is set for (`et0_reference_mm_day`, default 4.6 mm). The result is scaled per zone by `pls` (100 % = full) and limited to 0–2.0.

Example for a zone with a 60 s base time and `pls` 100:

| Next 24 h | ET0 | Rain | `wm` | Run |
| --- | --- | --- | --- | --- |
| Hot and dry | 6.9 mm | 0 mm | 1.5 | 90 s |
| Average | 4.6 mm | 0 mm | 1.0 | 60 s |
| Cool and cloudy | 2.3 mm | 0 mm | 0.5 | 30 s |
| Rainy | 2.0 mm | 6 mm | 0 | 0 s |

Zones marked `ignore_rain`, for example under a roof, skip the rain deduction. If the forecast is missing or incomplete, the job sets `wm` to 1.0. The calculation and all settings are described in [code/pi_scripts/Readme.md](code/pi_scripts/Readme.md).

**Soil-moisture check.** A zone can be linked to a soil-moisture sensor. At 06:05 a second job reads that sensor's last three readings from the past 24 hours. It drops readings outside 0–100 % and sudden jumps. If at least two of the remaining readings are above the wet threshold (75 % by default), it sets the zone's `wm` to 0 for the day.

**Pulses and pauses.** An output stays on for at most 50 s at a time. Every output of the zone must then be off for at least 50 s before the next pulse, which keeps the solenoids and drivers from overheating. A 120 s run is therefore delivered as 50 + 50 + 20 s and takes at least 220 s. Only one pulse runs at a time, and zones that share an output, such as a pump, take turns. A zone can be owed at most 300 s. Manual requests add to the scheduled run, up to that cap.

**Restarts.** A restart during a watering cycle cancels the rest of that cycle. The device logs the reset reason and does not resume, so a pulse that browned out the supply is not retried. A scheduled hour is never watered twice, also across reboots. If water is owed but no pulse has run for 30 minutes, the device cancels the cycle.

**Changes apply at the next wake.** Between wakes the ESP32 is in light sleep, so the Pi cannot reach it. The device fetches its configuration when it wakes. Edits on the web page, manual watering requests and new `wm` values therefore take effect at the next wake. Scheduled runs start the same way: a zone scheduled for 08:00 runs at the first wake after 08:00, normally within 10 minutes.

**During watering.** The device wakes after each cooldown (about 50 s) and does one pass: it syncs the configuration, checks the switches, measures if due and runs at most one pulse per zone. Master or Irrigation off therefore stops a running cycle within one pass. A zone that is deleted, made inactive or given different outputs is cancelled. A changed base time applies from the next run. Readings stay on the 10-minute grid during and after watering. Each zone's watering time is sent to InfluxDB when the zone finishes or is cancelled, and queued while Wi-Fi is down.

**Without the Pi.** The ESP32 keeps running on the configuration cached in its flash memory (SPIFFS). Schedules continue as long as it has a valid time, either from the DS3231 RTC or from the last NTP sync while it stays powered. Each zone keeps its last `wm`, so a zone that the soil check set to 0 stays off until the Pi is back. Manual watering and data logging need the Pi.

## Hardware

| Part | Role |
| --- | --- |
| ESP32 (WROOM) | Runs the firmware. |
| Board 5v5 | Default PCB. 16 shift-register output channels for valve and pump drivers, I²C for a DS3231 RTC and a BME280, 1-Wire for a DS18B20, analog inputs for soil-moisture sensors. |
| Valves and pumps | 12 V solenoid valves and pumps, switched by drivers on the output channels. |
| Sensors (optional) | BME280 (air temperature, humidity, pressure), DS18B20 (soil temperature), capacitive soil-moisture sensors (analog). |
| Raspberry Pi | Node-RED, InfluxDB 2.x and the Python jobs, on the same LAN as the ESP32. |
| Power | The author's installation runs on a 12 V lead-acid battery charged by a solar panel ([diagram](docs/pictures/systemdiagramSolar.png)). |

<img src="docs/pictures/SystemdiagrammV3_3.png" alt="System layout: ESP32, sensors, output drivers and Raspberry Pi" width="560">

| Hardware | PlatformIO environment |
| --- | --- |
| Board 5v5 | `esp32doit-devkit-v1` (default) |
| ESP32 DevKit wired directly to drivers (one pump, three valves) | `esp32doit-devkit-v1-gpio`, see [custom board profile](docs/custom-board-profile.md) |
| Board 1v3838 (legacy) | `esp32doit-devkit-v1-board1` |

The `-wifibench`, `-cyclebench` and `-offline` environments are bench builds with a simulated clock ([testing](docs/testing.md#esp32-bench)). PCB designs and Gerber files are in [fzz-layout/](fzz-layout/README.md).

## Repository layout

```text
code/esp_32ard_bewae/  ESP32 firmware (PlatformIO), board profiles, SPIFFS sample files in data/
code/pi_scripts/       Pi jobs: forecast collector, weather adjustment, soil-moisture check
node-red-flows/        Node-RED flow, web page source, API tests, local demo
fzz-layout/            Fritzing PCB designs and Gerber files
docs/                  Testing, custom board profile, diagrams and photos
scripts/test.py        Runs the local test suites
```

## Setup

You need PlatformIO and a Raspberry Pi with Node-RED. InfluxDB 2.x is needed for data logging and the Pi jobs. The weather adjustment also needs Python 3 and an OpenWeatherMap API key.

### 1. Node-RED

1. Import [bewaeConfigPageFlow.json](node-red-flows/bewaeConfigPageFlow.json) and deploy it. The configuration is stored at `/data/bewae/full-config.json`. Mount that directory persistently when Node-RED runs in Docker.
2. Open `http://<pi-address>:1880/bewae-working` and add a device. Its name must match the `DEVICE_NAME` you set in the firmware. New devices start with every switch off.

The HTTP API has no authentication, so keep it on a trusted LAN. See [node-red-flows/Readme.md](node-red-flows/Readme.md) for the API and optional remote logging.

### 2. InfluxDB (optional)

Create a bucket and a write token for the firmware. Without InfluxDB, add `-D PUBDATA=false` to the build flags. This turns off sensor reads and all data logging.

### 3. ESP32 firmware

In `code/esp_32ard_bewae/`, copy `src/connection.template.h` to `src/connection.h`, which is gitignored. Set the Wi-Fi credentials, the Pi address (`SERVER`), the NTP server, `DEVICE_NAME` and the InfluxDB settings. Then build and upload:

```sh
pio run -e esp32doit-devkit-v1 -t upload
pio run -e esp32doit-devkit-v1 -t uploadfs
pio device monitor -b 9600
```

`uploadfs` replaces the cached configuration with the sample files in `data/`. These are bench fixtures: they turn every switch on and define two test zones. The first sync with the device from step 1 replaces them. The firmware uses a 128 KB SPIFFS partition. A board flashed from an older layout has no cached configuration until `uploadfs` or the first sync. Keep pumps and valves disconnected until the output channels are checked ([bench checks](docs/testing.md#esp32-bench)).

### 4. Pi jobs (optional)

On the Pi, copy [config.template.json](code/pi_scripts/config.template.json) to `config.json`, then fill in the InfluxDB, OpenWeatherMap, location and Node-RED settings. Install `requests` and `influxdb-client`, and add the jobs from [bewae.cron.template](code/pi_scripts/bewae.cron.template) to the crontab.

### 5. Enable

On the web page, add zones and turn on the switches:

- **Master** turns watering and measurements on or off. The device keeps syncing while it is off.
- **Irrigation** allows scheduled and manual watering.
- **Datalogging** turns on sensor readings.

**Manual watering** queues a single run of 1–300 s for a zone, which starts at the next wake. You can cancel it until the device has picked it up.

![Irrigation section with sample zones](docs/pictures/demo-irrigation.png)

## Testing

```sh
python scripts/test.py
```

This runs the Node-RED API and web page tests, the Pi adjustment tests, and host builds of the board output mappings and the wake-cycle logic. It needs Python 3 with `requests` and `influxdb-client`, Node.js 22 or later, and a C++17 compiler. No devices or services are needed. [docs/testing.md](docs/testing.md) also covers a local demo of the web page and a bench checklist for the ESP32.

## Documentation

| Document | Contents |
| --- | --- |
| [MANUAL_CONFIGURATION.md](MANUAL_CONFIGURATION.md) | Config files and fields, sensor modes and calibration, output channels, firmware constants |
| [code/pi_scripts/Readme.md](code/pi_scripts/Readme.md) | Pi jobs, `config.json` fields, adjustment formula |
| [node-red-flows/Readme.md](node-red-flows/Readme.md) | Flow setup, HTTP API, remote logging (LogFire) |
| [fzz-layout/README.md](fzz-layout/README.md) | PCB designs and wiring |
| [docs/custom-board-profile.md](docs/custom-board-profile.md) | ESP32 DevKit wired directly to drivers |
| [docs/testing.md](docs/testing.md) | Test suite, web page demo, bench checks |
| [roadmap.md](roadmap.md) | Open work |

## Background

The project started as a way to keep balcony plants watered during several weeks away, using a drip kit, hoses and a pump. It was then extended from a plain timer to watering based on schedules, sensors and the weather.

<img src="docs/pictures/bewaeV3%28Sommer%29.jpg" alt="Balcony installation, summer" width="480">
