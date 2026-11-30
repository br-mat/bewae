////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2022
// see gitHub for author info
//
// Config file, setting constants and macros.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CONFIG_H__
#define __CONFIG_H__


#define RasPi 1

#ifndef CONFIG_FILE_PATH
#define CONFIG_FILE_PATH "/config.JSON" //specifies name of config file stored within spiffs
#endif

#ifndef RUNNING_FILE_PATH
#define RUNNING_FILE_PATH "/running.Json"
#endif

// marker holding the last synced server _ts — deliberately on SPIFFS so that
// uploading a new filesystem image invalidates it together with the configs
#ifndef CFG_TS_PATH
#define CFG_TS_PATH "/cfg_ts.txt"
#endif

#ifndef WEB_PREFIX
#define WEB_PREFIX "/bewae/get-config"
#endif

#ifndef WEB_TS_PREFIX
#define WEB_TS_PREFIX "/bewae/get-ts"
#endif

#ifndef DEVICE_CONFIG_PATH
#define DEVICE_CONFIG_PATH "/deviceConfig"
#endif

#ifndef IRRIG_CONFIG_PATH
#define IRRIG_CONFIG_PATH "/plantConfig"
#endif

#ifndef SENS_CONFIG_PATH
#define SENS_CONFIG_PATH "/sensorConfig"
#endif

#ifndef JSON_SUFFIX
#define JSON_SUFFIX ".Json"
#endif

#ifndef CONF_FILE_SIZE
#define CONF_FILE_SIZE 8192 // estimate at https://arduinojson.org/v6/assistant/#/step1
#endif

#ifndef MAX_GROUP_LENGTH
#define MAX_GROUP_LENGTH 20 //Max Group length
#endif


///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Pin & Adress configuration
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifndef DS3231_I2C_ADDRESS
#define DS3231_I2C_ADDRESS 0x68 //adress rtc module
#endif

#ifndef BME280_I2C_ADDRESS
#define BME280_I2C_ADDRESS 0x76 //adress bme module
#endif

#ifndef oneWireBus
#define oneWireBus 5 // GPIO where the DS18B20 is connected to
#endif


///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Board / hardware selection — change this one line to switch hardware configuration
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Supported: Helper_config1_Board5v5 and Helper_config1_Board1v3838
// GPIO example: select esp32doit-devkit-v1-gpio in PlatformIO
#ifndef HW_BOARD
#define HW_BOARD Helper_config1_Board5v5
#endif

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// default variable definitions & constants
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// reverse shiftregister output in case of optocoupler (v-pins)
#ifndef INVERT_SHIFTOUT
#define INVERT_SHIFTOUT true // set true if using negative logic relais
#endif

// publish data flag (DEBUG FLAG)
#ifndef PUBDATA
#define PUBDATA true // set true if you dont want to pub data
#endif

// debug flag
#ifndef DEBUG
#define DEBUG 1
#endif

// debug spam flag (show all logged info)
#ifndef DEBUG_SPAM
//#define DEBUG_SPAM 1
#endif

// sensor field
#ifndef INFLUXDB_FIELD
#define INFLUXDB_FIELD "bewae-sensors"
#endif

// pump & transistor max on time
#ifndef max_active_time_sec
#define max_active_time_sec 50 //max time active of each solenoid ==> SECOND
#endif

// hard ceiling for the TOTAL water a single group may still owe (scheduled + manual override).
// max_active_time_sec caps one pulse, this caps how many pulses a group can chain. ==> SECOND
#ifndef max_total_water_time_sec
#define max_total_water_time_sec 300
#endif

#ifndef measure_intervall
#define measure_intervall 600000UL //~10 min, measurement intervall ==> MILLISECOND
#endif

#ifndef SOLENOID_COOLDOWN
#define SOLENOID_COOLDOWN 30000UL //min cooldown time of each solenoid ==> MILLISECOND
#endif

#ifndef DRIVER_COOLDOWN
#define DRIVER_COOLDOWN 50000UL // min cooldown of drivers and hardware (somewhat depending on max_active_time_sec)
#endif

// duty owed without any pulse for this long cancels the watering cycle ==> MILLISECOND
#ifndef STALL_TIMEOUT_MS
#define STALL_TIMEOUT_MS (30UL * 60000UL)
#endif

// a wake this much earlier than the measurement interval still measures ==> MILLISECOND
#ifndef MEASURE_TOLERANCE_MS
#define MEASURE_TOLERANCE_MS 2000UL
#endif

// shortest sleep between two wakes ==> MILLISECOND
#ifndef SLEEP_FLOOR_MS
#define SLEEP_FLOOR_MS 1000UL
#endif

// sleeps up to this length keep WiFi enabled (skip disableWiFi()) ==> MILLISECOND
// 0 = WiFi off for every sleep. A connection kept across a manual light sleep did not survive on the
// bench: every sync after such a sleep failed, so Master off could not stop a running cycle.
#ifndef SHORT_SLEEP_MS
#define SHORT_SLEEP_MS 0UL
#endif

// longest sleep when no pulse is possible ==> MILLISECOND
// The offline bench wakes once per simulated hour, so its fast clock still hits every scheduled hour.
#ifndef LONG_SLEEP_MS
#ifdef OFFLINE_TEST
#define LONG_SLEEP_MS SIM_HOUR_MS
#else
#define LONG_SLEEP_MS measure_intervall
#endif
#endif

// number of possible solenoids (v-pins)
#ifndef max_groups
#define max_groups 32
#endif

// Timeout in milliseconds for each LogFire HTTP connect or read when enabled.
// A reused connection can trigger a reconnect and a second attempt.
#ifndef LOGFIRE_TIMEOUT_MS
#define LOGFIRE_TIMEOUT_MS 250
#endif

// Time the WiFi driver needs to settle between mode changes. The radio is powered
// down every cycle (disableWiFi -> WIFI_OFF), and coming back up needs real
// milliseconds — too short and begin() fails with "config failed" /
// esp_wifi_get_mac 12289 and the stack stays dead until reboot. ==> MILLISECOND
#ifndef WIFI_MODE_SETTLE_MS
#define WIFI_MODE_SETTLE_MS 100
#endif

// Longer settle used when the driver refused to enter STA mode at all
#ifndef WIFI_RESET_SETTLE_MS
#define WIFI_RESET_SETTLE_MS 500
#endif

// Simulated clock (bench builds only): how much wall time one simulated hour takes.
// Active when SIM_CLOCK or OFFLINE_TEST is defined; never in a production build.
#ifndef SIM_HOUR_MS
#define SIM_HOUR_MS 10000UL
#endif

// time factors
#ifndef uS_TO_S_FACTOR
#define uS_TO_S_FACTOR 1000000 //Conversion factor for micro seconds to seconds
#endif

#ifndef TIME_TO_SLEEP
#define TIME_TO_SLEEP  8 //Time ESP32 will go to sleep (in seconds)
#endif

#ifndef measurement_LSB
#define measurement_LSB 0.01008018 //LSB in Volt! - REPLACE with your specific value, derives from voltage devider and
                                            //resolution of adc
#endif

#ifndef measurement_LSB5V
#define measurement_LSB5V 0.00151581243 //LSB in Volt! - REPLACE with your specific value, derives from voltage devider and
                                            //resolution of adc
#endif

// time & timezonerelated stuff
const int SECONDS_PER_HOUR = 3600;
const int gmtOffset_hours = 1;
const int daylightOffset_hours = 1;

#endif
