////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// Shared firmware services for time, connectivity, configuration, and telemetry.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef FIRMWARE_SERVICES_H
#define FIRMWARE_SERVICES_H

#ifndef DEBUG
#define DEBUG
#endif

#ifndef PATH_LENGTH
#define PATH_LENGTH 25
#endif

#include <WiFi.h>
#include <InfluxDbClient.h>
#include <Arduino.h>
#include <config.h>
#include <ArduinoJson.h>
#include <SPIFFS.h>
#include <Crypto.h>
#include "time.h"

class Board;

class FirmwareServices {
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
    bool readTime(Board& board, struct tm* timeinfo);
    // rtc method get time
    struct tm readTimeRTC(Board& board);
    // ntp method get time
    struct tm readTimeNTP();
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
    // timestamp_ns 0 = no timestamp, the server stamps the point on arrival
    bool pubInfluxData(InfluxDBClient* influx_client, String sensor_name, String field_name, float value,
                       uint64_t timestamp_ns = 0);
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
    // true if the local slices are usable, including checksummed empty plant and sensor lists
    bool localConfigUsable();
    // last successfully synced server _ts, stored on SPIFFS next to the config files
    String readLocalTs();
    bool writeLocalTs(const String& ts);
    // sync config with server
    bool syncConfig();
    // create empty file
    bool createFile(const char* filePath);
};

#endif
