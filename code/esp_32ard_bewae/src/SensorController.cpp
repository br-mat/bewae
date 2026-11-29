////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This file contains a collection of closely related classes managing the measuring system. It includes functions to
// generating measurments of all sensors, interacting
// with various hardware components, and reading config files.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "SensorController.h"
#include "FirmwareServices.h"
#include "LogFire.h"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// BasicSensor
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Basic constructor
BasicSensor::BasicSensor(Board& board, FirmwareServices& services, Adafruit_BME280* bmeClass, DallasTemperature DallasTemp)
    : board(board), services(services), bmeModule(bmeClass), ds18b20Module(DallasTemp) {
}

// Basic Destructor
BasicSensor::~BasicSensor() {}

// function to publish a data point
bool BasicSensor::pubData(InfluxDBClient* influx_client, String name, String field, float value){
    return services.pubInfluxData(influx_client, name, field, value);
}

// funciton to publish a whole data vector
// Returns true only if every point was written — a partial publish is a failure,
// otherwise a half-empty upload looks identical to a healthy one in the log.
bool BasicSensor::pubVector(InfluxDBClient* influx_client, const std::vector<SensorData>& sensors) {
    int written = 0;
    int failed = 0;

    // Collect the publishable points first, so connectivity is only paid for
    // when there is actually something to send.
    std::vector<const SensorData*> queue;
    for (const SensorData& sensor : sensors) {
        if (!sensor.valid || isnan(sensor.data)) {
            LogFire.log("influx: skipping invalid reading \"" + sensor.name + "\"", 2);
            failed++;
            continue;
        }
        if (sensor.name.length() == 0) {
            LogFire.log("influx: skipping point with empty sensor name (field " + sensor.field + ")", 2);
            failed++;
            continue;
        }
        queue.push_back(&sensor);
    }

    if (queue.empty()) {
        LogFire.log("influx: no publishable points (" + String(failed) + " invalid)", 2);
        return false;
    }

#ifdef OFFLINE_TEST
    // Bench builds never touch the radio: print what would be sent so the
    // measurement path stays under test without a WiFi timeout per point.
    for (const SensorData* s : queue) {
        LogFire.log("influx (offline): would publish " + s->name + "=" + String(s->data)
                    + " (" + s->field + ")", 1);
    }
    LogFire.log("influx (offline): " + String(queue.size()) + " point(s) simulated, "
                + String(failed) + " invalid", 1);
    return failed == 0;
#else
    // Connectivity is a property of the batch, not of each point. connectWifi()
    // burns ~7.8s of retries when the network is down, so paying it per sensor
    // would waste minutes of battery per cycle during an outage.
    if (!services.connectWifi()) {
        LogFire.log("influx: WiFi unavailable, dropping " + String(queue.size())
                    + " point(s) this cycle (" + String(failed) + " already invalid)", 3);
        return false;
    }

    for (size_t i = 0; i < queue.size(); i++) {
        const SensorData* s = queue[i];
        if (services.pubInfluxData(influx_client, s->name, s->field, s->data)) {
            written++;
            continue;
        }
        failed++;
        // Distinguish "link died mid-batch" from "InfluxDB rejected this point":
        // only the former justifies abandoning the rest, and it caps the radio
        // cost at one further reconnect attempt instead of one per point.
        if (WiFi.status() != WL_CONNECTED) {
            int remaining = (int)(queue.size() - i - 1);
            if (remaining > 0) {
                LogFire.log("influx: connection lost mid-batch, abandoning " + String(remaining)
                            + " remaining point(s)", 3);
                failed += remaining;
            }
            break;
        }
    }

    LogFire.log("influx: " + String(written) + " point(s) written, " + String(failed) + " skipped/failed",
                failed ? 2 : 1);
    return failed == 0 && written > 0;
#endif
}


// handlers
float BasicSensor::analoghandler(int hardwarePin){
    services.disableWiFi(); // make sure to be able to use adc2 pins
    board.enablePeripherals();
    board.enableSensor();
    delay(3);
    // Read the value from the specified pin
    const int value = board.readAnalog(hardwarePin);
    if (value < 0) return NAN;
    return value;
}

float BasicSensor::analogVhandler(int virtualPin){
    // measurement performed either default or relative (in %); in case of problems increase delay of controll_mux
    services.disableWiFi();
    const int resultm = board.readMux(virtualPin);

    // Boards without a MUX inherit the stub, which reports -1. Do not pass that on as data.
    if (resultm < 0) {
        LogFire.log("sensor: vanalog channel " + String(virtualPin) + " unavailable on this board", 2);
        return NAN;
    }

    // return result (float)
    return resultm;
}

float BasicSensor::onewirehandler(){
    if (board.oneWirePin < 0) return NAN;
    board.enablePeripherals();
    this->ds18b20Module.begin();
    delayMicroseconds(200); // give sensor time to start up

    // Request temperature
    this->ds18b20Module.requestTemperatures();
    delay(2);

    // Read temperature from DS18B20 sensor
    float temperatureC = 0;
    temperatureC = this->ds18b20Module.getTempCByIndex(0);

    // -127 is the library's "no device on the bus" marker, 85 its power-on default
    if (temperatureC <= DEVICE_DISCONNECTED_C) {
        LogFire.log("sensor: DS18B20 not responding (soiltemp)", 2);
        return NAN;
    }

    // Return the measured and processed temperature value
    return temperatureC;
}

float BasicSensor::bmetemphandler(){
    if (!board.hasBme280) return NAN;
    board.enablePeripherals();
    board.enableSensor();
    delay(1); // give sensor time to settle
    if (!bmeModule->begin(BME280_I2C_ADDRESS)) {
        LogFire.log("sensor: BME280 not found (temp), check wiring", 2);
        return NAN;
    }
    float val = 0;
    val = bmeModule->readTemperature();
    return val;
}

float BasicSensor::bmehumhandler(){
    if (!board.hasBme280) return NAN;
    board.enablePeripherals();
    board.enableSensor();
    delay(1); // give sensor time to settle
    if (!bmeModule->begin(BME280_I2C_ADDRESS)) {
        LogFire.log("sensor: BME280 not found (hum), check wiring", 2);
        return NAN;
    }
    float val = 0;
    val = bmeModule->readHumidity();
    return val;
}

float BasicSensor::bmepresshandler(){
    if (!board.hasBme280) return NAN;
    board.enablePeripherals();
    board.enableSensor();
    delay(1); // give sensor time to settle
    if (!bmeModule->begin(BME280_I2C_ADDRESS)) {
        LogFire.log("sensor: BME280 not found (press), check wiring", 2);
        return NAN;
    }
    float val = 0;
    val = bmeModule->readPressure();
    return val;
}

float BasicSensor::measuref(const JsonObject& sensorConfig) {
    int additive_ = 0;
    float factor_ = 1.0;
    int high_limit_;
    int low_limit_;
    int virtualPin_;
    int hardwarePin_;

    // NAN = "no reading"; every early return below keeps it that way so a failed
    // sensor is dropped by pubVector instead of being published as a real value.
    float measurmentraw = NAN;
    float measurmentPub = NAN;

    // validate JSON: Check for the presence of the additive and factor properties
    /*
    if (sensorConfig.containsKey("add")) {
        additive_ = sensorConfig["add"].as<int>();
    } else {
        additive_ = 0.0;
    }
    if (sensorConfig.containsKey("fac")) {
        factor_ = sensorConfig["fac"].as<float>();
    } else {
        factor_ = 1.0;
    }*/
    if (sensorConfig.containsKey("hl")) {
        high_limit_ = sensorConfig["hl"].as<int>();
    } else {
        LogFire.log("measuref: 'hl' missing in sensor config", 2);
        return NAN;
    }
    if (sensorConfig.containsKey("ll")) {
        low_limit_ = sensorConfig["ll"].as<int>();
    } else {
        LogFire.log("measuref: 'll' missing in sensor config", 2);
        return NAN;
    }
    if (sensorConfig.containsKey("sp")) {
        virtualPin_ = sensorConfig["sp"].as<int>();
        hardwarePin_ = sensorConfig["sp"].as<int>();
    } else {
        LogFire.log("measuref: 'sp' missing in sensor config", 2);
        return NAN;
    }
    if (sensorConfig.containsKey("sm")) {
        String mode = sensorConfig["sm"];
        if (mode == String("analog")) {
            if (!board.checkAnalogPin(hardwarePin_)) {
                LogFire.log("measuref: invalid analog pin " + String(hardwarePin_), 2);
                return NAN;
            }
            measurmentraw = analoghandler(hardwarePin_);
        } else if (mode == String("vanalog")) {
            measurmentraw = analogVhandler(virtualPin_);
        } else if (mode == String("bmetemp")) {
            measurmentraw = bmetemphandler();
        } else if (mode == String("bmehum")) {
            measurmentraw = bmehumhandler();
        } else if (mode == String("bmepress")) {
            measurmentraw = bmepresshandler();
        } else if (mode == String("soiltemp")) {
            measurmentraw = onewirehandler();
        } else {
            LogFire.log("measuref: unknown mode '" + mode + "'", 2);
            return NAN;
        }
    } else {
        LogFire.log("measuref: 'sm' (sensor mode) missing in sensor config", 2);
        return NAN;
    }

    // A handler that could not read reports NAN — stop here, do not scale garbage
    if (isnan(measurmentraw)) {
        return NAN;
    }

    // check if rel measurement is needed
    if ((high_limit_ != 0) && (low_limit_ != 0)) {
        // constrain() silently pins every value to the lower bound when ll >= hl,
        // which looks like a frozen sensor. Reject the calibration instead.
        if (low_limit_ >= high_limit_) {
            LogFire.log("measuref: invalid calibration ll=" + String(low_limit_) + " >= hl="
                        + String(high_limit_) + ", reading dropped", 2);
            return NAN;
        }
        float temp = (float)measurmentraw;
        float result_;
        temp = measurmentraw + 0.5;
        result_ = constrain(temp, low_limit_, high_limit_);
        measurmentPub = map(result_, low_limit_, high_limit_, 1000, 0) / 10;
        LogFire.log("sensor \"" + sensorConfig["sn"].as<String>() + "\": raw=" + String(measurmentraw) + " -> " + String(measurmentPub) + "%", 0);
        return measurmentPub;
    }
    measurmentPub = factor_ * measurmentraw + additive_;
    LogFire.log("sensor \"" + sensorConfig["sn"].as<String>() + "\": raw=" + String(measurmentraw) + " -> " + String(measurmentPub), 0);

    // set class variable
    result = measurmentPub;

    // return result
    return measurmentPub;
}

SensorData BasicSensor::measurePoint(const String& id, const JsonObject& sensorConfig){
    String name_;
    String field_;

    // check passed name and field
    if (sensorConfig.containsKey("sn")) {
        name_ = sensorConfig["sn"].as<String>();
    }
    else{
        LogFire.log("measurePoint: 'sn' missing in sensor config id=" + id, 2);
    }
    if (sensorConfig.containsKey("sf")) {
        field_ = sensorConfig["sf"].as<String>();
    }
    else{
        field_ = INFLUXDB_FIELD;
        LogFire.log("measurePoint: 'sf' missing in sensor config id=" + id + ", defaulting to " + String(INFLUXDB_FIELD), 1);
    }

    // check if sensor is enabled (ss flag)
    if (sensorConfig.containsKey("ss") && sensorConfig["ss"].as<int>() != 1) {
        LogFire.log("sensor \"" + id + "\": disabled (ss!=1), skip", 0);
        SensorData dataPoint;          // valid stays false — nothing gets published
        dataPoint.name = name_;
        dataPoint.field = field_;
        return dataPoint;
    }

    // create and fill dataPoint
    SensorData dataPoint;
    dataPoint.data = measuref(sensorConfig);
    dataPoint.valid = !isnan(dataPoint.data) && name_.length() > 0;
    dataPoint.name = name_;
    dataPoint.field = field_;
    return dataPoint;
}





// getters & setters
String BasicSensor::getSensorName() const {
    return sensorName;
}

void BasicSensor::setSensorName(const String& name) {
    sensorName = name;
}

bool BasicSensor::getStatus() const {
    return status;
}

void BasicSensor::setStatus(bool status) {
    this->status = status;
}

float BasicSensor::getValue() const {
    return result;
}

void BasicSensor::setValue(float result) {
    this->result = result;
}