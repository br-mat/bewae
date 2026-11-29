#pragma once

#include "Board.h"
#include "config.h"

// Hardware configuration 1 (Board 1) alternative
class Helper_config1_Board1v3838 : public Board {
public:
    Helper_config1_Board1v3838() : Board(true, true, oneWireBus) {}
    uint8_t outputCount() const override { return 16; }
    void applyOutputs(uint32_t mask) override;
    // prepare low power mode (currently without light or deepsleep)
    void prepareSleep() override;
    // controlls multiplexer to extend GPIO pins
    int readMux(int channel) override;
    // enable 3v3 and others to other devices
    void enablePeripherals() override;
    // disable 3v3 and others to other devices
    void disablePeripherals() override;
    // enable 3v3 and others to other devices
    void enableSensor() override;
    // disable 3v3 and others to other devices
    void disableSensor() override;
    // set pinmode of all registered pins elements to OUT/INPUT
    void begin() override;
    // config specific function call
    bool checkAnalogPin(int pin) const override;

private:
    enum Pins {
        PWM = 32,
        SW_SENS = 4,
        SW_SENS2 = 25,
        SW_3_3V = 23,
        EN_MUX_1 = 5,
        S3_MUX_1 = 16,
        S2_MUX_1 = 17,
        S1_MUX_1 = 18,
        S0_MUX_1 = 19,
        SIG_MUX_1 = 39, // input pins
        ST_CP_SHFT = 26,
        DATA_SHFT = 33,
        SH_CP_SHFT = 27
    };
    // iteratble configuratoin pins
    const uint8_t output_pins[12] = {PWM, SW_SENS, SW_SENS2, SW_3_3V, EN_MUX_1, S3_MUX_1, S2_MUX_1, S1_MUX_1, S0_MUX_1, ST_CP_SHFT, DATA_SHFT, SH_CP_SHFT};
    // configured input pins
    const uint8_t input_pins[1] = {SIG_MUX_1};
};

// Hardware configuration 2 (Board 5)
class Helper_config1_Board5v5 : public Board {
public:
    Helper_config1_Board5v5() : Board(true, true, oneWireBus) {}
    uint8_t outputCount() const override { return 16; }
    void applyOutputs(uint32_t mask) override;
    // prepare low power mode (currently without light or deepsleep)
    void prepareSleep() override;
    // enable 3v3 and others to other devices
    void enablePeripherals() override;
    // disable 3v3 and others to other devices
    void disablePeripherals() override;
    // enable 3v3 and others to other devices
    void enableSensor() override;
    // disable 3v3 and others to other devices
    void disableSensor() override;
    // set pinmode of all registered pins elements to OUT/INPUT
    void begin() override;
    // config specific function call
    bool checkAnalogPin(int pin) const override;

private:
    enum Pins {
        PWM = 32,
        SW_SENS = 4,
        SW_SENS2 = 25,
        SW_3_3V = 23,
        ST_CP_SHFT = 17,
        DATA_SHFT = 13,
        SH_CP_SHFT = 16
    };
    // iteratble configuratoin pins
    const uint8_t output_pins[7] = {PWM, SW_SENS, SW_SENS2, SW_3_3V, ST_CP_SHFT, DATA_SHFT, SH_CP_SHFT};
    // configured input pins
    const uint8_t input_pins[7] = {26, 27, 39, 18, 15, 34, 36};
    const uint8_t analog_pins[6] = {26, 27, 39, 15, 34, 36};
};

#ifdef HW_BOARD_HEADER
#include HW_BOARD_HEADER
#endif
