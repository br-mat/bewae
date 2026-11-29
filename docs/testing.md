# Testing Bewae

## Local checks

Install Python 3, Node.js (22 or later), and a C++17 compiler. On Windows with MSVC, open a Visual Studio Developer Command Prompt. If your system Python is managed by the OS, use a virtual environment. From the repository root, run:

```sh
python -m pip install requests influxdb-client
python scripts/test.py
```

The runner prints one result per suite and shows details on failure. It checks the Node-RED config API and browser-side save logic, the Pi weather multipliers, and the firmware's board mappings with simulated GPIO. It uses temporary files and needs no devices, credentials, or live services.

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

For Wi-Fi and manual watering, use `esp32doit-devkit-v1-wifibench` on the spare and point its local `connection.h` at a separate test Node-RED instance that the ESP32 can reach over the LAN. Start with a dedicated device name and master off. Set up two active groups on channels `0,1` and `0,2`, each set to 2 seconds and scheduled for every hour, and a third disabled group on `0,3`. Read the serial monitor or enable [optional LogFire](../node-red-flows/Readme.md#optional-logfire) to view logs over the LAN.

| Case | Expected result |
| --- | --- |
| Enable master and irrigation with two groups sharing a pump | Both scheduled groups finish in order with a pump cooldown between them. A disabled group stays idle. |
| Queue watering for an active group | The request clears when the ESP32 claims it. Check the log for one manual run. |
| Delete the final group with the ESP32 connected | The next config sync clears the cached plant list. A later scheduled hour produces no watering pulse. |
| Turn master off | The next sync applies the switch and prevents new pulses. |

Both bench environments use the Board 5v5 mapping and a simulated clock. For the [custom GPIO profile](custom-board-profile.md), upload `esp32doit-devkit-v1-gpio` and use the same Wi-Fi checklist. That target uses normal time, so queue a manual run for a quick check and use a real scheduled hour for the schedule check. Verify driver input signals, RTC, and sensors separately on the hardware that has those parts.
