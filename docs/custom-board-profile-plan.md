# Custom board profile implementation notes

The firmware uses one board interface for GPIO and shift-register builds. Board profiles own channel mapping, output polarity, power control, and sensor capabilities. Shared firmware services handle clocks, SPIFFS, configuration sync, and telemetry.

The irrigation controller owns pulse timing, shared-output cooldowns, and the checkpoint written before opening a valve. It validates channels against the selected board before actuating a group. Scheduled watering needs a valid clock.

- [Wiring and profile setup](custom-board-profile.md)
- [Host and ESP32 bench checks](testing.md)
