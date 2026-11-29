////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This file contains a collection of closely related classes managing the measuring system. It includes functions to
// generating measurments of all sensors, interacting
// with various hardware components, and reading config files.
//
// The goal is to store all the virtual pins we want to measure in a configuration file.
// Then use the helper function to retrieve all the keys from the virtual pin group
// and initialize the corresponding sensor classes when we want to take measurements.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef SENSOR_CONTROLLER_H
#define SENSOR_CONTROLLER_H

#include <Arduino.h>
#include <Board.h>
#include <InfluxDbClient.h>
#include <ArduinoJson.h>
#include <vector>

class FirmwareServices;
#include <functional>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Sensor Setup
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////    

// Setup a oneWire instance to communicate with any OneWire devices
//OneWire WireBus(oneWireBus);

// Pass our oneWire reference to Dallas Temperature sensor 
//DallasTemperature sensors(&WireBus);

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Data structure
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// basic data structure with name and value
// valid == false means "do not publish": sensor disabled, misconfigured, or read failed.
// Publishing a 0 in those cases would look like a real measurement to Grafana and to
// the Pi's soil-moisture check.
struct SensorData {
    String name;
    String field;
    float data = NAN;
    bool valid = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// BasicSensor
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// This is the Basic class holding sensor name, a status variable and a dummy measure function
class BasicSensor {
  public:
    // Basic constructor that takes the name of the sensor as an argument
    BasicSensor(Board& board, FirmwareServices& services, Adafruit_BME280* bmeClass, DallasTemperature DallasTemp);

    // Basic Destructor
    virtual ~BasicSensor();

    // Publishing Data

    // function to publish a data point
    bool pubData(InfluxDBClient* influx_client, String name, String field, float value);
    // funciton to publish a whole data vector, true only if every valid point was written
    bool pubVector(InfluxDBClient* influx_client, const std::vector<SensorData>& sensors);

    // handlers
    float analoghandler(int hardwarePin);
    float analogVhandler(int virtualPin);
    float onewirehandler();
    float bmetemphandler();
    float bmehumhandler();
    float bmepresshandler();

    // measure function 
    float measuref(const JsonObject& sensorConfig);
    SensorData measurePoint(const String& id, const JsonObject& sensorConfig);

    // setters & getters
    String getSensorName() const;
    void setSensorName(const String& name);

    bool getStatus() const;
    void setStatus(bool status);

    float getValue() const;
    void setValue(float result);

  private:
    Board& board;
    FirmwareServices& services;
    String sensorName; // Name of the sensor (currently unused)
    bool status;       // Status of the sensor (true = on, false = off) (currently unused)
    float result;      // result value
    uint8_t bmeaddr;
    uint8_t ds18b20pin;

    Adafruit_BME280* bmeModule; // BME280 sensor instance
    DallasTemperature ds18b20Module;
};
#endif