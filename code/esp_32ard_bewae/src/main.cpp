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
#include <WiFi.h>
#include <ArduinoJson.h>
#include <DallasTemperature.h>

//custom
#include <BoardProfiles.h>
#include <FirmwareServices.h>
#include <IrrigationController.h>
#include <SensorController.h>
#include <SwitchController.h>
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

// initialise WiFi
WiFiClient wificlient;

// initialise Hardware Helper class — board selected via HW_BOARD in config.h
HW_BOARD board;
FirmwareServices services;

// Create a BasicSensor instance
BasicSensor Sensors(board, services, &bme, soilsensorGlobal);

// Create an instance of the InfluxDBClient class with the specified URL, database name and token
InfluxDBClient influx_client(INFLUXDB_URL, INFLUXDB_ORG, INFLUXDB_DB_NAME, INFLUXDB_TOKEN);

//######################################################################################################################
//----------------------------------------------------------------------------------------------------------------------
//---- SOME ADDITIONAL FUNCTIONS ---------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
//######################################################################################################################

// Task implementation can be found on bottom of code

// sensoring implementation, returns timestamp of next event in UL
long sensoringTask();
// fetch manual watering overrides from server, write to running.Json, set thirsty
// hour_changed: true if Phase 1 detected a new hour (enables scheduled+override combination)
bool checkOverrides(bool hour_changed, int current_hour, int current_day);
bool hasPendingDuty(const struct tm& now);

// Why the ESP32 last restarted. setup() only runs after a real reset (light sleep
// resumes in loop()), so every boot line in the log is one restart.
static const char* resetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "interrupt-watchdog";
    case ESP_RST_TASK_WDT:  return "task-watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep-sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
  }
}

// A restart nobody asked for: supply dip, crash or watchdog.
static bool resetWasUnexpected(esp_reset_reason_t reason) {
  return reason == ESP_RST_BROWNOUT || reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT ||
         reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
}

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
  // Logged here for serial and again in the boot line below, which is the first
  // line that reaches the HTTP log once Wi-Fi is up.
  const esp_reset_reason_t resetReason = esp_reset_reason();
  const uint8_t bootLevel = resetWasUnexpected(resetReason) ? 2 : 1;
  const String bootInfo = String(" reset=") + resetReasonName(resetReason);
  LogFire.log("setup start" + bootInfo, bootLevel);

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
  LogFire.log("bewae boot (offline)" + bootInfo, bootLevel);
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
  LogFire.log("bewae boot" + bootInfo, bootLevel);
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
  // Persistent state — statics survive across loop() calls (light sleep preserves RAM)
  static uint8_t last_hour = 255;         // 255 = sentinel: evaluate the schedule on first enabled wake
  static unsigned long last_sense_ms = 0; // tracks last sensor read timestamp

  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  // Phase 1: WAKE — read the clock and poll configuration
  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  board.enablePeripherals();
  delay(10);

  struct tm now = {};
  const bool timeValid = services.readTime(board, &now);
  if (!timeValid) {
    now = {};
    now.tm_hour = -1; // Manual requests can still run without a schedule hour.
  }

#ifndef OFFLINE_TEST
  services.wakeModemSleep();
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && services.syncConfig()) LogFire.log("sync: config error", 2);
#endif

  SwitchController switches(&services);

  LogFire.log(
    String("wake ") +
    String(now.tm_hour) + ":" + (now.tm_min < 10 ? "0" : "") + String(now.tm_min) +
    " main=" + String(switches.getMainSwitch()) +
    " irrig=" + String(switches.getIrrigationSystemSwitch()) +
    " data=" + String(switches.getDataloggingSwitch()) +
    " heap=" + String(ESP.getFreeHeap()) + "B", 0);

  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  // Phase 2: Check the refreshed switches before accepting commands or resuming duty.
  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  const bool mainOn = switches.getMainSwitch();
  const bool irrigationOn = mainOn && switches.getIrrigationSystemSwitch();
  const bool hour_changed = timeValid && now.tm_hour != last_hour;
  bool thirsty = false;
  if (irrigationOn) {
    const bool pending = hasPendingDuty(now);
#ifndef OFFLINE_TEST
    const bool accepted = connected && checkOverrides(hour_changed, now.tm_hour, now.tm_mday);
#else
    const bool accepted = false;
#endif
    thirsty = hour_changed || pending || accepted;
    last_hour = timeValid ? now.tm_hour : 255;
  } else {
    last_hour = 255;
  }

  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  // Phase 3: SENSE — if datalogging on and interval elapsed, read sensors
  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  if (mainOn && switches.getDataloggingSwitch() && (millis() - last_sense_ms > measure_intervall)) {
    LogFire.log("sense: reading sensors", 1);
#ifndef OFFLINE_TEST
    if (WiFi.status() != WL_CONNECTED) services.wakeModemSleep();
#endif
    sensoringTask();
    last_sense_ms = millis();
  }

  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  // Phase 4: WATER — if thirsty and irrigation on, run watering loop to completion
  // Safety: activate() blocks for full duration; NEVER interrupted; cooldowns enforced by readyToWater()
  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  if (thirsty) {
    String path = String(IRRIG_CONFIG_PATH) + String(JSON_SUFFIX);
    DynamicJsonDocument doc = services.getJsonDoc(path.c_str());

    if (doc.isNull() || !doc.is<JsonObject>()) {
      LogFire.log("water: config invalid", 3);
    } else {
      JsonObject groups = doc.as<JsonObject>();
      // "checksum" is bookkeeping, not a group — don't count it against the limit
      int numgroups = groups.size();
      if (groups.containsKey("checksum")) numgroups--;

      if (numgroups > max_groups) {
        LogFire.log("water: too many groups=" + String(numgroups), 3);
      } else {
        // Keep the bounded group list off the task stack and reuse its capacity.
        static std::vector<IrrigationController> controllers;
        controllers.clear();
        controllers.reserve(numgroups);

        for (JsonPair group : groups) {
          if (strcmp(group.key().c_str(), "checksum") == 0) continue;
          controllers.emplace_back(board, services);
          if (!controllers.back().loadScheduleConfig(group)) {
            LogFire.log("water: schedule load failed group=" + String(group.key().c_str()) + ", skipping it", 3);
            controllers.pop_back();
          }
        }

        LogFire.log("water: starting cycle h=" + String(now.tm_hour) + ", " +
                    String(controllers.size()) + " groups loaded", 1);

#ifndef OFFLINE_TEST
        if (WiFi.status() != WL_CONNECTED) services.wakeModemSleep();
#endif
        board.enablePeripherals();

        // Use the SAME timestamp that decided to water (Phase 1), not a fresh read.
        // Re-reading here let the two disagree: Phase 1 flags the hour change and sets
        // `thirsty`, then 20-35s of sync/sense/publish pass, and a second read could land
        // in the next hour — so a group scheduled for the triggering hour was evaluated
        // against a later one and silently skipped ("starting cycle h=17" followed by
        // "skip (not scheduled h=20)"). Reusing `now` keeps the decision consistent with
        // its trigger, keeps last_hour and up[] stamped with the same hour, and saves an
        // RTC/NTP round trip per watering cycle.
        const struct tm& waterTime = now;

        bool still_watering = true;
        while (still_watering) {
          delay(15);
          int finStatus = 0;
          for (IrrigationController& group : controllers) {
            finStatus += group.watering_task_handler(waterTime);
            delay(500);
          }
          if (!finStatus) {
            still_watering = false;
          } else {
            Serial.flush();
            esp_light_sleep_start();
          }
        }
        LogFire.log("water: complete", 1);

        ////////////////////////////////////////////////////////////////////////////////////////////////////////////
        // Report delivered water. Deliberately AFTER the watering loop: no network call
        // may ever sit between a valve opening and closing, so a slow InfluxDB write can
        // only delay the sleep, never a running irrigation.
        // Measurement = group name (own series per group), field = "watering", value = seconds.
        // A group that was due but got 0s is still reported, so a wm=0 suppression is
        // visible as data instead of looking like a device outage.
        ////////////////////////////////////////////////////////////////////////////////////////////////////////////
#ifndef OFFLINE_TEST
        if (PUBDATA) {
          int reported = 0;
          for (IrrigationController& group : controllers) {
            if (!group.wasDueThisCycle()) continue;
            int secs = group.getWateredSeconds();
            if (services.pubInfluxData(&influx_client, String(group.getName()),
                                       String("watering"), (float)secs)) {
              reported++;
            }
            LogFire.log("water: reported group \"" + String(group.getName()) + "\" = "
                        + String(secs) + "s", 1);
          }
          if (reported) LogFire.log("water: " + String(reported) + " group report(s) published", 1);
        }
#endif
      }
    }
  }

  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  // Phase 5: SLEEP — WiFi down, peripherals off, sleep ~10 min
  ////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
  services.disableWiFi();
  board.disablePeripherals();

  {
    if (!mainOn) LogFire.log("sleep: main off", 0);
    int sleepMin = (int)(measure_intervall / 60000);
    if (!timeValid) {
      LogFire.log("sleep: " + String(sleepMin) + "min (clock unavailable)", 1);
    } else {
      int wakeMin = (now.tm_min + sleepMin) % 60;
      int wakeHour = (now.tm_hour + (now.tm_min + sleepMin) / 60) % 24;
      LogFire.log(
        String("sleep: ") + String(sleepMin) + "min until " +
        String(wakeHour) + ":" + (wakeMin < 10 ? "0" : "") + String(wakeMin), 1);
    }
  }

  board.prepareSleep();
#ifndef OFFLINE_TEST
  Serial.flush();
  unsigned long sleepTarget = millis() + measure_intervall;
  while (millis() < sleepTarget) {
    delayMicroseconds(500);
    esp_light_sleep_start();
  }
#endif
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
// Duty saved before a reset or a failed pulse write may still be pending this wake.
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
bool hasPendingDuty(const struct tm& now) {
  DynamicJsonDocument runDoc = services.readRuntimeConfig();
  for (JsonPair group : runDoc.as<JsonObject>()) {
    if (strcmp(group.key().c_str(), "checksum") == 0) continue;
    JsonObject state = group.value().as<JsonObject>();
    if (state["dty"].as<int>() <= 0) continue;
    JsonArray lastRun = state["up"].as<JsonArray>();
    if (state["ovr"].as<int>() == 1 ||
        (lastRun.size() >= 2 && lastRun[0].as<int>() == now.tm_hour &&
         lastRun[1].as<int>() == now.tm_mday)) return true;
  }
  return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Claim the exact server commands before storing duty. A stale or unconfirmed
// claim cannot energize a valve. Retain existing duty if an override is in progress.
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
bool checkOverrides(bool hour_changed, int current_hour, int current_day) {
  String webPath = String(WEB_PREFIX) + "?deviceName=" + DEVICE_NAME + "&fileType=overrideConfig";
  DynamicJsonDocument overrideDoc = services.getJSONConfig(SERVER, NODERED_PORT, webPath.c_str());
  if (!overrideDoc.is<JsonObject>() || overrideDoc.size() == 0) return false;

  String plantPath = String(IRRIG_CONFIG_PATH) + String(JSON_SUFFIX);
  DynamicJsonDocument plantDoc = services.readConfigFile(plantPath.c_str());
  DynamicJsonDocument runDoc = services.readRuntimeConfig();
  if (!plantDoc.is<JsonObject>() || !runDoc.is<JsonObject>()) return false;

  JsonObject overrides = overrideDoc.as<JsonObject>();
  DynamicJsonDocument clearDoc(CONF_FILE_SIZE);
  clearDoc["deviceName"] = DEVICE_NAME;
  JsonObject requests = clearDoc.createNestedObject("requests");

  for (JsonPair group : plantDoc.as<JsonObject>()) {
    const char* key = group.key().c_str();
    if (strcmp(key, "checksum") == 0) continue;
    JsonObject entry = overrides[key].as<JsonObject>();
    const char* id = entry["id"] | "";
    if (entry["active"].as<int>() != 1 || !id[0] || entry["duration"].as<int>() <= 0) continue;
    if (!IrrigationController::verifyScheduleConfig(group, board) || !group.value()["ps"].as<int16_t>()) continue;

    JsonObject state = runDoc[key].as<JsonObject>();
    if (state["ovr"].as<int>() == 1 && state["dty"].as<int>() > 0) continue;
    requests[key] = id;
  }
  if (!requests.size() || clearDoc.overflowed()) return false;

  String clearPayload;
  serializeJson(clearDoc, clearPayload);
  String response;
  DynamicJsonDocument clearResult(CONF_FILE_SIZE);
  if (!services.postJSON(SERVER, NODERED_PORT, "/bewae/clear-override", clearPayload, response) ||
      deserializeJson(clearResult, response) ||
      !clearResult["cleared"].is<JsonObject>()) {
    LogFire.log("override: claim could not be confirmed", 2);
    return false;
  }

  JsonObject cleared = clearResult["cleared"].as<JsonObject>();
  bool accepted = false;
  for (JsonPair claim : cleared) {
    const char* key = claim.key().c_str();
    const char* requested = requests[key] | "";
    const char* id = claim.value() | "";
    if (!id[0] || strcmp(id, requested) != 0) continue;

    JsonObject entry = overrides[key].as<JsonObject>();
    JsonObject group = plantDoc[key].as<JsonObject>();
    int combined = min(entry["duration"].as<int>(), max_total_water_time_sec);
    JsonArray lastRun = runDoc[key]["up"].as<JsonArray>();
    const bool sameHour = current_hour >= 0 && lastRun.size() >= 2 && lastRun[0].as<int>() == current_hour &&
                          lastRun[1].as<int>() == current_day;
    if (sameHour) {
      combined += constrain(runDoc[key]["dty"].as<int>(), 0, max_total_water_time_sec);
    } else if (hour_changed && current_hour >= 0 && current_hour < 24 &&
               (group["wt"].as<uint32_t>() & (1UL << current_hour))) {
      const float wm = group.containsKey("wm") ? constrain(group["wm"].as<float>(), 0.0f, 2.0f) : 1.0f;
      combined += max(0, (int)(group["pw"].as<int16_t>() * wm));
      runDoc[key].remove("up");
      JsonArray up = runDoc[key].createNestedArray("up");
      up.add(current_hour);
      up.add(current_day);
    }

    runDoc[key]["dty"] = min(combined, max_total_water_time_sec);
    runDoc[key]["ovr"] = 1;
    accepted = true;
  }

  if (!accepted) return false;
  if (!services.writeRuntimeConfig(runDoc)) {
    LogFire.log("override: failed to store claimed duty", 3);
    return false;
  }
  LogFire.log("override: claimed " + String(cleared.size()), 1);
  return true;
}
