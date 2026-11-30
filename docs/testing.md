# Testing Bewae

## Local checks

Install Python 3, Node.js (22 or later), and a C++17 compiler. On Windows with MSVC, open a Visual Studio Developer Command Prompt. If your system Python is managed by the OS, use a virtual environment. From the repository root, run:

```sh
python -m pip install requests influxdb-client
python scripts/test.py
```

The firmware suites compile with the C++17 compiler: on Windows, run the tests from a Visual Studio Developer prompt or after `vcvars64.bat`. The "Wake cycle logic" suite also needs ArduinoJson. PlatformIO fetches it on the first firmware build, so build once before you run the tests.

The runner prints one result per suite and shows details on failure. It checks the Node-RED config API and browser-side save logic, the Pi weather multipliers, the firmware's board mappings with simulated GPIO, and the wake-cycle decisions (cooldowns, manual requests, restarts, sleep planning) on a simulated device. It uses temporary files and needs no devices, credentials, or live services.

## Dashboard demo

```sh
npm install --prefix node-red-flows --no-save --no-package-lock node-red@4
node node-red-flows/demo.js
```

Open [the demo dashboard](http://127.0.0.1:18888/bewae-working). The current Node-RED flow starts on localhost with a sample balcony and three plant groups. Try changing an irrigation schedule, then queue and cancel a request in **Manual watering**. The demo keeps the request queued until you cancel it. Stop the demo with Ctrl+C to discard your changes.

![Manual watering dashboard with a queued 15-second request for Tomatoes](pictures/demo-manual-watering.png)

## ESP32 bench

Keep the pump, valves, and drivers disconnected. From `code/esp_32ard_bewae/`, create `src/connection.h` from `src/connection.template.h` if it does not already exist. For an offline run, the template values are enough.

```sh
pio run -e esp32doit-devkit-v1-offline -t upload
pio run -e esp32doit-devkit-v1-offline -t uploadfs
pio device monitor -b 9600
```

Use a spare ESP32 for this test. `uploadfs` replaces its SPIFFS contents with the sample files under `data/`. In the serial log, look for a scheduled group to activate and finish, with a cooldown before the next group uses the same outputs.

For Wi-Fi and manual watering, use `esp32doit-devkit-v1-wifibench` on the spare and point its local `connection.h` at a separate test Node-RED instance that the ESP32 can reach over the LAN. The build always reports as device `Tester`, so create that device and start with master off. Set up two active groups on channels `0,1` and `0,2`, each set to 2 seconds and scheduled for every hour, and a third disabled group on `0,3`. Read the serial monitor or enable [optional LogFire](../node-red-flows/Readme.md#optional-logfire) to view logs over the LAN.

| Case | Expected result |
| --- | --- |
| Enable master and irrigation with two groups sharing a pump | Both scheduled groups finish in order with a pump cooldown between them. A disabled group stays idle. |
| Queue watering for an active group | The request clears when the ESP32 claims it. Check the log for one manual run. |
| Delete the final group with the ESP32 connected | The next config sync clears the cached plant list. A later scheduled hour produces no watering pulse. |
| Turn master off | The next sync applies the switch and prevents new pulses. |

Both bench environments use the Board 5v5 mapping and a simulated clock. For the [custom GPIO profile](custom-board-profile.md), upload `esp32doit-devkit-v1-gpio` and use the same Wi-Fi checklist. That target uses normal time, so queue a manual run for a quick check and use a real scheduled hour for the schedule check. Verify driver input signals, RTC, and sensors separately on the hardware that has those parts.

### Wake-cycle checks

During a watering cycle the device wakes after each cooldown (about 50 s) and does one pass. `-wifibench` runs 10 s per simulated hour, so one 50 s pulse spans five "hours". Use `esp32doit-devkit-v1-cyclebench` for cycle tests. It has the same setup as `-wifibench`, but 10 minutes per simulated hour and the real limits: 50 s pulses, 50 s cooldowns, 10-minute readings. Use the same spare board. The build always reports as device `Tester`, so create that device in Node-RED; a bench board then can't claim or report for a real device. Set the groups to 60 to 120 s so that each needs more than one pulse.

```sh
pio run -e esp32doit-devkit-v1-cyclebench -t upload
pio run -e esp32doit-devkit-v1-cyclebench -t uploadfs
```

Run the first case before the others: the emergency stop depends on it.

| Case | Expected result |
| --- | --- |
| Watch the log of every short wake during a cycle | Each wake logs `syncConfig: skip` or `Successfully synched Config!`. A `failed to sync` line during a cycle means Master off would not reach the device. Every wake reconnects Wi-Fi (about 2 s): a connection kept across the sleep failed this check on the bench. |
| Two groups on channels `0,1` and `0,2` scheduled for the same hour | Each pulse is at most 50 s. Channel 0 is off for at least 50 s between any two pulses, also between the groups. |
| Turn master off during a cycle | A pulse that is already running finishes. The cycle stops at the next wake, and no further pulse runs. |
| Mid-cycle, change the base time of a running group | The running cycle keeps its duty. The new base time applies from the next scheduled run. |
| Mid-cycle, delete a running group, or make it inactive or change its channels | The group is cancelled at the next wake. Its partial watering time is reported. Other groups continue. |
| Queue a manual run while a group is watering | The request is claimed at the next wake. Its seconds add to the remaining duty and are delivered first. |
| Queue a second manual run for the same group | It waits on the server until the first is used up. |
| Queue enough manual seconds to pass 300 s in total | The total stays at 300 s, and the log shows the dropped seconds. |
| Watch the readings in InfluxDB during and after a cycle | Readings stay on the 10-minute grid. There is no gap and no burst after watering. |
| Finish or cancel a group | One watering report per group appears in InfluxDB with the time the group finished and the partial seconds if cancelled. |

The long sleep is at most 10 minutes when nothing is owed. The device does not sleep past the next measurement.

### Restart checks

The simulated clock restarts at hour 0 after a reboot, so restart cases need real NTP time. Use `esp32doit-devkit-v1-gpio`. It is a production build with real 50 s cooldowns, and it publishes to the real InfluxDB bucket. Use a separate device name and test zone names. `GpioIrrigationBoard` has outputs 0 to 3 only, so test zones need `pp` in that range. Schedule the zones for the next real hour or use a manual run.

| Case | Expected result |
| --- | --- |
| Press EN or cut power during a pulse | The rest of the cycle is cancelled and nothing resumes. The log shows the reset reason. |
| Reboot later in the same scheduled hour, after a cycle | The hour is not watered again. |
| Reboot after a cycle was cancelled by a restart | The cancelled hour is not restarted. The next scheduled hour runs normally. |
