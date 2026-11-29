// Source: br-mat/logfire bd9b71c94cb6bf454c046cc995b412bb26f82420 (arduino/LogFire).
// Bewae adds a configurable HTTP connect and read timeout via setTimeout().
#ifndef LOGFIRE_H
#define LOGFIRE_H

#include <Arduino.h>

// Network logging needs the ESP32 or ESP8266 WiFi stack. On every other board
// the library is built without network code and log() only prints, so the
// same sketch compiles on any Arduino board.
#if defined(ESP32) || defined(ESP8266)
  #define LOGFIRE_NETWORK
#endif

#ifdef ESP32
  #include <WiFi.h>
  #include <HTTPClient.h>
#elif defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266HTTPClient.h>
  #include <WiFiClient.h>
#endif

class LogFireClass {
public:
    void begin(const char* deviceName, const char* host, uint16_t port = 1880);
    void log(const char* message, uint8_t level = 0);
    void log(const String& message, uint8_t level = 0);
    void mirrorSerial(bool enable);
    void localOnly(bool enable);
    void setOutput(Print& output);
    void setTimeout(uint16_t ms);

private:
    String _deviceName;
    String _host;
    uint16_t _port = 1880;
    bool _mirrorSerial = true;
    bool _localOnly = false;
    Print* _output = &Serial;

    #ifdef LOGFIRE_NETWORK
    uint16_t _timeoutMs = 1000;
    HTTPClient _http;
    bool _connected = false;

    #ifdef ESP8266
    WiFiClient _wifiClient;
    #endif

    String _buildUrl();
    void _ensureConnected();
    void _disconnect();
    void _drainBody();
    #endif
};

extern LogFireClass LogFire;

#endif
