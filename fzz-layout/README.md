# Hardware

## Board 5v5

Board 5v5 is the default ESP32 PCB. It provides shift-register outputs for pump and valve drivers, I²C for the DS3231 RTC and BME280, 1-Wire for soil temperature, and analog sensor inputs.

<img src="../docs/pictures/bewae3_3_board5v5_final_Leiterplatte.png" alt="Board 5v5 PCB layout" width="480">

- [Fritzing design](bewae3_3_board5v5_final.fzz) and [Gerber archive](bewae3_3_board5v5_final.zip)
- [System wiring](../docs/pictures/SystemdiagrammV3_3.png) and [solar wiring](../docs/pictures/systemdiagramSolar.png)
- [Firmware channel mapping](../MANUAL_CONFIGURATION.md#virtual-pins-vpins) and [sensor modes](../MANUAL_CONFIGURATION.md#sensor-modes)

## ESP32 DevKit

The [GPIO profile](../docs/custom-board-profile.md) documents the external drivers for one pump and three valves, with an optional analog soil-moisture input.

## Legacy boards

[Board 1v3838](bewae3_3_board1v3_838.fzz) has a legacy firmware build target for existing installations. This directory also contains earlier Fritzing designs and fabrication files.

See the [firmware setup](../README.md#1-esp32-firmware) and [ESP32 bench checks](../docs/testing.md#esp32-bench) before connecting loads.
