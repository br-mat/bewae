#pragma once

#include "Board.h"
#include <Arduino.h>
#include <driver/gpio.h>

// ESP32-WROOM example with one shared pump and three normally closed valves.
// GPIO signals go to external driver inputs with pull resistors that hold the loads off at reset.
class GpioIrrigationBoard final : public Board {
public:
    uint8_t outputCount() const override { return sizeof(outputs) / sizeof(outputs[0]); }

    void begin() override {
        for (const Output& output : outputs) {
            // Set the inactive latch level before enabling the GPIO output.
            gpio_set_level(output.pin, !output.activeHigh);
            pinMode(output.pin, OUTPUT);
        }
        applyOutputs(0);
    }

    void applyOutputs(uint32_t mask) override {
        // Turn the pump off before closing valves and open valves before starting the pump.
        if (!(mask & 1u)) setOutput(0, false);
        for (uint8_t channel = 1; channel < outputCount(); ++channel) {
            setOutput(channel, (mask & (1u << channel)) != 0);
        }
        if (mask & 1u) setOutput(0, true);
    }

    bool checkAnalogPin(int pin) const override { return pin == GPIO_NUM_34; }

private:
    struct Output {
        gpio_num_t pin;
        bool activeHigh;
    };

    const Output outputs[4] = {
        {GPIO_NUM_25, true}, // Pump
        {GPIO_NUM_26, true}, // Valve 1
        {GPIO_NUM_27, true}, // Valve 2
        {GPIO_NUM_32, true}, // Valve 3
    };

    void setOutput(uint8_t channel, bool on) {
        const Output& output = outputs[channel];
        gpio_set_level(output.pin, on == output.activeHigh);
    }
};
