# Custom ESP32 board profiles

The `esp32doit-devkit-v1-gpio` environment uses an ESP32-WROOM DevKit with a shared pump, three valves, and an optional analog moisture sensor. Create a device in Node-RED with the ID from `DEVICE_NAME` in `connection.h`.

| Node-RED channel | Driver input GPIO | Active level | Load |
| --- | --- | --- | --- |
| 0 | 25 | High | Shared pump |
| 1 | 26 | High | Valve 1 |
| 2 | 27 | High | Valve 2 |
| 3 | 32 | High | Valve 3 |

Connect each GPIO to an external driver input that accepts 3.3 V logic. Use drivers and supplies rated for the pump and valve loads, with inductive-load protection. Pull each driver input to its inactive level while the ESP32 is held in reset. For this active-high example, that means a pull-down. Confirm the inactive levels at boot, reset, and sleep with the loads disconnected. [ESP32 GPIO reference](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html#gpio-summary) · [TI guide to inductive loads](https://www.ti.com/lit/an/slvae30e/slvae30e.pdf)

Make three active groups with `pp` set to `[0, 1]`, `[0, 2]`, and `[0, 3]`. Pick schedules and durations as usual. For a sensorless installation, leave data logging off. To use the optional sensor, enable data logging and add a sensor in `analog` mode with `sp: 34`. Power the sensor and keep its output within the ESP32 ADC input range. [Irrigation and sensor configuration](../MANUAL_CONFIGURATION.md)

After a cold boot, schedules wait for NTP. Manual watering can run whenever the device can claim the request and both switches are on. The ESP32 clock keeps time through light sleep and network outages while powered.

## Adapt the profile

1. Copy [GpioIrrigationBoard.h](../code/esp_32ard_bewae/src/GpioIrrigationBoard.h) into the firmware `src` directory under a new name. Rename the class and edit the output table and ADC pin check.
2. Copy the GPIO environment in [platformio.ini](../code/esp_32ard_bewae/platformio.ini) and set `HW_BOARD` to the new class and `HW_BOARD_HEADER` to the new header. Select that environment when building.
3. Keep channel 0 assigned to the pump if you use the example’s output ordering. The firmware enables requested valve channels before enabling the pump channel and switches the pump off before clearing the valves.

Board 5v5 is the default shift-register target. The `esp32doit-devkit-v1-board1` environment is retained for legacy Board 1v3838 installations.
