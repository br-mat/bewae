#pragma once

#include <stdint.h>

class Board {
public:
    static constexpr uint8_t maxOutputChannels = 32;

    virtual void begin() = 0;
    virtual uint8_t outputCount() const = 0;
    // A set bit energizes the corresponding logical channel. Zero turns everything off.
    virtual void applyOutputs(uint32_t mask) = 0;

    virtual void prepareSleep() { applyOutputs(0); }
    virtual void enablePeripherals() {}
    virtual void disablePeripherals() { applyOutputs(0); }
    virtual void enableSensor() {}
    virtual void disableSensor() {}

    virtual bool checkAnalogPin(int pin) const { return false; }
    virtual int readAnalog(int pin);
    virtual int readMux(int channel) { return -1; }

    const bool hasRtc;
    const bool hasBme280;
    const int oneWirePin;

protected:
    Board(bool rtc = false, bool bme280 = false, int oneWire = -1)
        : hasRtc(rtc), hasBme280(bme280), oneWirePin(oneWire) {}
    ~Board() = default;
};
