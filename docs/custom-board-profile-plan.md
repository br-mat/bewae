# Bewae custom board profile plan

Start from `devBranch` at `fdaf85f`. The first custom build should run on a plain ESP32 with a shared 5 V pump, three independently controlled solenoid valves, and an optional analog soil-moisture sensor. A user should be able to adapt it by copying one board profile and selecting it in PlatformIO. The ESP32 uses the existing Node-RED page and configuration protocol for schedules, durations, and Water Now.

## 1. Give the board control of its outputs

- Replace the irrigation controller’s `shiftvalue(...)` calls with a board operation that applies a logical output mask. A zero mask means all outputs off. The board owns the mapping to hardware, active polarity, output count, and initialization and shutdown sequence.
- Keep pulse duration, cooldowns for shared channels, and duty persistence in `IrrigationController`. Retain the write-before-open checkpoint and publish telemetry after the pulse. Preserve both concrete shift-register boards with their existing sequencing and polarity settings.
- Validate every logical channel before activating a group. Give each board a separate definition of valid ADC inputs. Check the Board 5 ADC list and the legacy board’s GPIO39 input direction against the ESP32 pin capabilities and the schematics.

## 2. Ship a four-output GPIO example

- Add a copyable profile and a selectable PlatformIO environment. The example has four GPIOs connected to external driver inputs, with the pump on logical channel 0 and the valves on 1–3. Document GPIO choices and active levels for the exact ESP32 variant used by the example.
- Define the off level for each channel and make that the state at startup, reset, and shutdown. Confirm that the chosen external drivers hold the loads off while the ESP32 pins are high impedance. Provide one optional ADC-capable moisture input and let watering operate with sensing disabled.
- Document the clock behavior for builds without a battery-backed RTC. Use network time and the ESP32 clock while valid. Skip scheduled watering when the time is unknown, including after a cold start without an available time source. Apply same-hour schedule logic only when time is valid.

| Zone | Node-RED `pp` | Logical outputs |
| --- | --- | --- |
| Zone 1 | `[0, 1]` | Pump and valve 1 |
| Zone 2 | `[0, 2]` | Pump and valve 2 |
| Zone 3 | `[0, 3]` | Pump and valve 3 |

## 3. Separate the board from shared services

- Use the selected board consistently in the controller and at sensor call sites. Remove the sensor’s mixture of an injected helper and direct calls to the global instance so a test can supply simulated hardware.
- Move SPIFFS persistence, Node-RED sync, and InfluxDB publishing out of the hardware interface in a follow-up commit. Keep the existing file formats, HTTP endpoints, and telemetry fields. Keep the board profile focused on GPIO, power control, output sequencing, and sensor capabilities.

## Verification

- Build the default Board 5 production target, Board 1v3838, the existing bench targets, and the GPIO example. Check that the production binaries exclude bench behavior.
- Run the existing Node and Python regressions. Exercise scheduled watering and Water Now through the same Node-RED flow. Verify invalid channel rejection, shared-pump cooldown, optional sensing, and behavior before and after time synchronization.
- On the bench with loads disconnected, observe all four driver inputs during power-up, reset, sleep, wake, and watering. Confirm that each configured zone drives only its valve plus the pump and returns both to off. Verify the firmware’s checkpoint and recovery using simulated or disconnected outputs before testing with water.
