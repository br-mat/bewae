////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// The Helper Classes should form representation of the Hardware.
// This file contains a collection of helper functions for the irrigation system, enerating timestamps, 
// controlling solenoids and pumps, reading and writing to config files and 
// interacting with various hardware components.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __Helper_H__
#define __Helper_H__

#ifndef DEBUG
#define DEBUG
#endif

#ifndef PATH_LENGTH
#define PATH_LENGTH 25
#endif

#include <WiFi.h>
#include <InfluxDbClient.h>
#include <Arduino.h>
#include "driver/adc.h"
#include <config.h>
#include <ArduinoJson.h>
#include <SPIFFS.h>
#include <Crypto.h>
#include "time.h"

class HelperBase{
public:
    // return timestamp as string
    String timestamp(struct tm timedata);
    // return timestamp as string
    String timestampNTP();
    // copy string from dest to src
    void copy(int* src, int* dst, int len);
    // Convert normal decimal numbers to binary coded decimal 
    uint8_t dec_bcd(uint8_t val);
    // Convert binary coded decimal to normal decimal numbers 
    uint8_t bcd_dec(uint8_t val);
    // set Time on RTC module (old)
    void set_time(uint8_t second, uint8_t minute, uint8_t hour, uint8_t dayOfWeek, uint8_t dayOfMonth, uint8_t month, uint8_t year);
    // set time on RTC Module
    bool setTime(struct tm timeinfo);
    // read Time procedure testing (new)
    bool readTime(struct tm* timeinfo);
    // rtc method get time
    struct tm readTimeRTC();
    // ntp method get time
    struct tm readTimeNTP();
    // Analog measurment routine returning read value as int
    int readAnalogRoutine(uint8_t gpiopin);
    // disables Wifi module saving power
    bool disableWiFi();
    // enables Wifi & connect to configured Wifi
    bool connectWifi();
    // disable wifi and reduce clock speed
    void setModemSleep();
    // enable wifi and set clock to normal speed
    void wakeModemSleep();
    // disabling Bluetooth module (not used currently)
    void disableBluetooth();
    // Loads the config file and sets the values of the member variables
    DynamicJsonDocument readConfigFile(const char path[PATH_LENGTH]);
    // Saves the values of the member variables to the config file
    bool writeConfigFile(DynamicJsonDocument jsonDoc, const char path[PATH_LENGTH]);
    DynamicJsonDocument readRuntimeConfig();
    bool writeRuntimeConfig(const DynamicJsonDocument& jsonDoc);
    // send data to influxdb, return true when everything is ok
    bool pubInfluxData(InfluxDBClient* influx_client, String sensor_name, String field_name, float value);
    // blink onboard led for visual signals
    void blinkOnBoard(String howLong, int times);
    // returns requestet JSON object (key) of specified file
    DynamicJsonDocument getJsonDoc(const char* filepath, const char* key = nullptr);
    // HTTP GET request to the a configured server retrieving JSON config data
    DynamicJsonDocument getJSONConfig(const char* server, int serverPort, const char* serverPath);
    // HTTP POST JSON payload to server, returns true on HTTP 200
    bool postJSON(const char* server, int serverPort, const char* serverPath, const String& payload, String& response);
    // This function calculates the SHA-256 hash of the input content and returns the hash as a hexadecimal string.
    String sha256(String content);
    // This function verifies the integrity of received JSON data by comparing its checksum with a calculated checksum.
    bool verifyChecksum(DynamicJsonDocument& JSONdata);
    // check struct, return true when all good
    bool verifyTM(struct tm timeinfo);
    // calculate hash of a json doc without optional contained hash value ("checksum")
    String calculateJSONHash(DynamicJsonDocument& JSONdata);
    // routine to check and update config file (from raspberrypi server)
    bool updateConfig(const char* fileType);
    // fetch device-level _ts from server (lightweight, ~50 bytes); empty string on failure
    String getRemoteTs(const char* deviceName);
    // true only if all three local config slices exist and parse as non-empty objects
    bool localConfigUsable();
    // last successfully synced server _ts, stored on SPIFFS next to the config files
    String readLocalTs();
    bool writeLocalTs(const String& ts);
    // sync config with server
    bool syncConfig();
    // create empty file
    bool createFile(const char* filePath);

    // virtual functions

    // set shift register to value (8 bit)
    virtual void shiftvalue8b(uint8_t val, bool invert = false);
    // set shift register with more bits (32 bit)
    virtual void shiftvalue(uint32_t val, uint8_t numBits, bool invert = false);
    static constexpr uint8_t outputWidth = 0;
    // prepare low power mode (currently without light or deepsleep)
    virtual void system_sleep();
    // dummy function
    virtual void controll_mux(uint8_t channel, String mode, int *val);
    // enable 3v3 and others to other devices
    virtual void enablePeripherals();
    // disable 3v3 and others to other devices
    virtual void disablePeripherals();
    // enable 3v3 and others to other devices
    virtual void enableSensor();
    // disable 3v3 and others to other devices
    virtual void disableSensor();
    // check if passed pin is valid
    virtual bool checkAnalogPin(int pin_check);
};

// Hardware configuration 1 (Board 1) main
class Helper_config1_main : public HelperBase{
  // Default
};

// Hardware configuration 1 (Board 1) alternative
class Helper_config1_Board1v3838 : public HelperBase{
public:
    static constexpr uint8_t outputWidth = 16;
    // set shift register to value (8 bit)
    void shiftvalue8b(uint8_t val, bool invert = false) override;
    // set shift register with more bits (32 bit)
    void shiftvalue(uint32_t val, uint8_t numBits, bool invert = false) override;
    // prepare low power mode (currently without light or deepsleep)
    void system_sleep() override;
    // controlls multiplexer to extend GPIO pins
    void controll_mux(uint8_t channel, String mode, int *val) override;
    // enable 3v3 and others to other devices
    void enablePeripherals() override;
    // disable 3v3 and others to other devices
    void disablePeripherals() override;
    // enable 3v3 and others to other devices
    void enableSensor() override;
    // disable 3v3 and others to other devices
    void disableSensor() override;
    // set pinmode of all registered pins elements to OUT/INPUT   
    void setPinModes();
    // config specific function call
    bool checkAnalogPin(int pin_check) override;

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
    const uint8_t output_pins[13] = {PWM, SW_SENS, SW_SENS2, SW_3_3V, EN_MUX_1, S3_MUX_1, S2_MUX_1, S1_MUX_1, S0_MUX_1, SIG_MUX_1, ST_CP_SHFT, DATA_SHFT, SH_CP_SHFT};
    // configured input pins
    const uint8_t input_pins[1] = {39};
};

// Hardware configuration 2 (Board 5)
class Helper_config1_Board5v5 : public HelperBase{
public:
    static constexpr uint8_t outputWidth = 16;
    // set shift register to value (8 bit)
    void shiftvalue8b(uint8_t val, bool invert = false) override;
    // set shift register with more bits (32 bit)
    void shiftvalue(uint32_t val, uint8_t numBits, bool invert = false) override;
    // prepare low power mode (currently without light or deepsleep)
    void system_sleep() override;
    // enable 3v3 and others to other devices
    void enablePeripherals() override;
    // disable 3v3 and others to other devices
    void disablePeripherals() override;
    // enable 3v3 and others to other devices
    void enableSensor() override;
    // disable 3v3 and others to other devices
    void disableSensor() override;
    // set pinmode of all registered pins elements to OUT/INPUT
    void setPinModes();
    // config specific function call
    bool checkAnalogPin(int pin_check) override;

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
};

// allowing to use HelperClass without having to create an instance of the class
extern HW_BOARD HWHelper;

#endif
