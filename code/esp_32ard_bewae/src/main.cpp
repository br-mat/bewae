////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This is the main source file for the irrigation system. It is responsible for monitoring all sensor values,
// handling the watering procedure, and communicating with the Raspberry Pi to get and send data.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Standard
#include <Arduino.h>
#include <Wire.h>
#include <SPIFFS.h>
#include <OneWire.h>

//external
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>
#include <ArduinoJson.h>
#include <DallasTemperature.h>
#include <esp_system.h>

//custom
#include <BoardProfiles.h>
#include <FirmwareServices.h>
#include <Marker.h>
#include <SensorController.h>
#include <WakeCycle.h>
#include <WakeLogic.h>
#include <config.h>
#include <LogFire.h>

#include <connection.h>
#undef ssid

//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- GLOBAL VARIABLES AND DEFINITIONS --------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################
// Setup a oneWire instance to communicate with any OneWire device
OneWire oneWireGlobal;

// Pass our oneWire reference to Dallas Temperature sensor 
DallasTemperature soilsensorGlobal(&oneWireGlobal);

// use I2C interface
Adafruit_BME280 bme;

// initialise Hardware Helper class — board selected via HW_BOARD in config.h
HW_BOARD board;
FirmwareServices services;

// Create a BasicSensor instance
BasicSensor Sensors(board, services, &bme, soilsensorGlobal);

// Create an instance of the InfluxDBClient class with the specified URL, database name and token
InfluxDBClient influx_client(INFLUXDB_URL, INFLUXDB_ORG, INFLUXDB_DB_NAME, INFLUXDB_TOKEN);

// Created in setup(): the core needs millis() at boot and the marker read from SPIFFS.
WakeLogic* wakeLogic = nullptr;
WakeCycle* wakeCycle = nullptr;

//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- SOME ADDITIONAL FUNCTIONS ---------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################

// Task implementation can be found on bottom of code

// sensoring implementation, returns timestamp of next event in UL
long sensoringTask();
// name of the last reset reason, for the boot warning after a restart with an open marker
const char* resetReasonName(esp_reset_reason_t reason);

//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- SETUP -----------------------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################

void setup() {
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// init
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  //setCpuFrequencyMhz(80);
  // configure low power timer
  esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * uS_TO_S_FACTOR);

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// configure pin mode
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  if (board.oneWirePin >= 0) oneWireGlobal.begin(board.oneWirePin);
  board.begin();

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// initialize serial
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  Serial.begin(9600);
  delay(1);
  // Keep serial logs available from boot, including in builds with HTTP logging.
  LogFire.mirrorSerial(true);
  LogFire.localOnly(true);
  LogFire.log("setup start", 1);

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// initialize SPIFFS
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  if (!SPIFFS.begin(true)) {
    LogFire.log("SPIFFS mount failed", 3);
    return;
  }
  LogFire.log("SPIFFS ok free=" + String(SPIFFS.totalBytes() - SPIFFS.usedBytes()) + "B", 1);

  /*
  fs::File file = SPIFFS.open(CONFIG_FILE_PATH);
  if(!file){
    #ifdef DEBUG
    Serial.println("Failed to open file for reading");
    #endif
    return;
  }
  file.close();*/

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Initialize the RTC bus. Sensor drivers initialize when a measurement is due.
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  board.enablePeripherals();
  if (board.hasRtc || board.hasBme280) Wire.begin();

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// init time and date
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifdef OFFLINE_TEST
  // OFFLINE_TEST: skip NTP/WiFi time sync.
  LogFire.log("bewae boot (offline)", 1);
  delay(30);
#else
  services.wakeModemSleep();
  delay(1);
  struct tm local = services.readTimeNTP();
#if defined(BEWAE_LOGFIRE_HTTP) && BEWAE_LOGFIRE_HTTP
  LogFire.begin(DEVICE_NAME, SERVER, NODERED_PORT);
  LogFire.setTimeout(LOGFIRE_TIMEOUT_MS);
  LogFire.localOnly(false);
#endif

  if (services.verifyTM(local)) {
    LogFire.log("NTP synced", 1);
    if (board.hasRtc) services.setTime(local);
  } else {
    LogFire.log("NTP sync failed", 2);
  }
  delay(100);
  LogFire.log("bewae boot", 1);
#endif

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//init Irrigation Controller instance and update config
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifndef OFFLINE_TEST
  services.wakeModemSleep();
  delay(1);
  // update the config file stored in spiffs
  // in order to work a RasPi with node-red and configured flow is needed
  if(services.syncConfig()){
    LogFire.log("Config sync error in setup", 2);
  }
#else
  LogFire.log("OFFLINE_TEST: skipping syncConfig", 1);
#endif
  {
    String filePath = String(IRRIG_CONFIG_PATH) + String(JSON_SUFFIX);
    DynamicJsonDocument jsonDoc = services.readConfigFile(filePath.c_str());
    if (jsonDoc.isNull()) {
      LogFire.log("irrig config missing on boot", 3);
    } else {
      LogFire.log("setup done heap=" + String(ESP.getFreeHeap()) + "B", 1);
    }
  }

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Watering state: nothing resumes after a restart (D6), the marker only tells which hour already ran
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  wakeLogic = new WakeLogic(wakeLimits(), millis());
  {
    // readRuntimeConfig(): {} for a missing file (Missing), a null document after a checksum failure (Unreadable)
    Marker stored;
    const BootRead read = decodeMarker(services.readRuntimeConfig(), stored);
    switch (wakeLogic->onBoot(read, stored)) {
      case BootReport::Interrupted:
        // open:true also covers a manual request that was being claimed, before anything ran.
        LogFire.log(String("boot: restart during a watering cycle or a manual claim (reset reason ") +
                    resetReasonName(esp_reset_reason()) + ", sched " +
                    (stored.hasSched ? "h=" + String(stored.schedHour) + " d=" + String(stored.schedDay)
                                     : String("none")) +
                    "), nothing resumes", 2);
        break;
      case BootReport::Unreadable:
        LogFire.log("boot: running.Json unreadable, the first hour with a valid clock and the hours either side "
                    "get no scheduled watering", 3);
        break;
      case BootReport::Normal:
        break;
    }
  }
  wakeCycle = new WakeCycle(*wakeLogic, board, services, influx_client, sensoringTask);

  board.prepareSleep();
  services.disableWiFi();
  delay(100);

}

//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- MAIN PROGRAM LOOP -----------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################
void loop(){
  // The SPIFFS mount failed in setup(): nothing to run on, just wait.
  if (!wakeCycle) {
    delay(measure_intervall);
    return;
  }
  wakeCycle->runOnce();
}
//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- MAIN PROGRAM END -------------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################



////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// sensoring - returns timestamp of next event
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
long sensoringTask(){
  LogFire.log("sensors: start", 1);

  if(!PUBDATA){
    LogFire.log("sensoringTask skipped: PUBDATA=false", 2);
    return millis();
  }

  // turn on additional systems
  board.enablePeripherals();
  board.enableSensor();
  // Create data vector to collect and publish later
  std::vector<SensorData> dataVec;
  std::vector<SensorData> dataVecTest;

  DynamicJsonDocument configf(CONF_FILE_SIZE);
  String path = String(SENS_CONFIG_PATH) + String(JSON_SUFFIX);
  configf = services.readConfigFile(path.c_str());
  JsonObject obj;

  // handle analog pins
  obj = configf.as<JsonObject>();

  if(obj){
    LogFire.log("sensors: " + String(obj.size()) + " to read", 1);
    for (JsonObject::iterator it = obj.begin(); it != obj.end(); ++it){
      String id = it->key().c_str();
      // "checksum" is bookkeeping added by writeConfigFile(), not a measurement point
      if (id == String("checksum")) continue;
      JsonObject sensorConfig = it->value().as<JsonObject>();
      // an intentionally disabled sensor is not a fault — don't warn about it
      bool disabled = sensorConfig.containsKey("ss") && sensorConfig["ss"].as<int>() != 1;
      // create & fill data
      SensorData data = Sensors.measurePoint(id, sensorConfig);
      if (!data.valid) {
        // misconfigured or failed read — never publish a substitute value
        if (!disabled) {
          LogFire.log("sensor \"" + id + "\": no valid reading, not published", 2);
        }
        continue;
      }
      LogFire.log("sensor \"" + data.name + "\": " + String(data.data) + " (" + data.field + ")", 0);
      // Add the new SensorData object to the vector
      dataVecTest.push_back(data);
    }
  }

#if defined(SIM_CLOCK) || defined(OFFLINE_TEST)
  // BENCH ONLY: one synthetic point so the publish path can be verified end-to-end
  // without sensor hardware. Compiled out of production builds entirely — a config
  // left over from a bench run therefore cannot inject fake data into a real bucket.
  // Its own measurement name keeps it trivially filterable/deletable in InfluxDB.
  {
    SensorData sim;
    sim.name  = "bench_sim";
    sim.field = "value";
    sim.data  = 20.0f + 10.0f * sinf((float)millis() / 30000.0f); // slow sweep 10..30
    sim.valid = true;
    LogFire.log("bench: synthetic point bench_sim=" + String(sim.data), 1);
    dataVecTest.push_back(sim);
  }
#endif

  // Publish data vector
  if (dataVecTest.empty()) {
    LogFire.log("sensors: no valid readings this cycle, nothing to publish", 2);
  }
  else {
    bool success = Sensors.pubVector(&influx_client, dataVecTest);
    if(success){
      LogFire.log("Sensor data published", 1);
    }
    else{
      LogFire.log("InfluxDB publish incomplete", 2);
    }
  }
  // shut down additional systems
  board.disablePeripherals();
  board.disableSensor();

  return millis(); // finishing timestamp
}



////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Reset reason names for the boot log
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
const char* resetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external pin";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "SDIO";
    default: return "unknown";
  }
}
