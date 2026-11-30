#include "WakeCycle.h"

#include <WiFi.h>
#include <esp_sleep.h>
#include <time.h>

#include <algorithm>

#include "LogFire.h"
#include "Marker.h"
#include "SwitchController.h"
#include "config.h"

#include <connection.h>
#undef ssid

// Bench builds without a network never publish, so they don't queue reports either.
#ifdef OFFLINE_TEST
static constexpr bool kQueueReports = false;
#else
static constexpr bool kQueueReports = PUBDATA;
#endif

// running.Json v2 is tiny; the room is for the checksum writeConfigFile() appends.
static constexpr size_t kMarkerDocSize = 512;

Limits wakeLimits() {
  Limits limits;
  limits.maxPulseSeconds = max_active_time_sec;
  limits.maxTotalSeconds = max_total_water_time_sec;
  limits.cooldownMs = DRIVER_COOLDOWN > SOLENOID_COOLDOWN ? DRIVER_COOLDOWN : SOLENOID_COOLDOWN;
  limits.stallMs = STALL_TIMEOUT_MS;
  limits.measureIntervalMs = measure_intervall;
  limits.measureToleranceMs = MEASURE_TOLERANCE_MS;
  limits.longSleepMs = LONG_SLEEP_MS;
  limits.sleepFloorMs = SLEEP_FLOOR_MS;
  return limits;
}

// pw x wm, with wm constrained to 0-2.0 as before; clamped before the cast so no value can wrap.
static uint16_t scheduledSeconds(JsonObject group) {
  const float wm = group.containsKey("wm") ? constrain(group["wm"].as<float>(), 0.0f, 2.0f) : 1.0f;
  float seconds = group["pw"].as<float>() * wm;
  if (!(seconds > 0.0f)) return 0;   // also catches NaN
  if (seconds > max_total_water_time_sec) seconds = max_total_water_time_sec;
  return (uint16_t)seconds;
}

WakeCycle::WakeCycle(WakeLogic& logic, Board& board, FirmwareServices& services, InfluxDBClient& influx,
                     long (*sense)())
    : logic(logic), board(board), services(services), influx(influx), sense(sense), reports(max_groups) {}

void WakeCycle::runOnce() {
  // 1-2: clock, sync, switches, zones
  const WakeInputs in = gather();

  // 3a-e
  logic.applyWake(in);
  storeMarkerIfDirty();
  flushLog();

  // 3f
  claimManual(in);
  flushLog();

  // 4. The wake start is the anchor, so the readings stay on the interval grid however long the sync took.
  if (logic.measurementDue(in)) {
#ifndef OFFLINE_TEST
    if (WiFi.status() != WL_CONNECTED) services.wakeModemSleep();
#endif
    sense();
    logic.measured(in.now_ms);
    flushLog();
  }

  // 5
  runPass(in);
  queueReports(logic.finishPass());
  storeMarkerIfDirty();
  flushLog();

  // 6
  flushReports();

  // 7
  const SleepPlan plan = logic.sleepPlan(in, millis());
  flushLog();
  sleep(plan);
}

WakeInputs WakeCycle::gather() {
  WakeInputs in{};
  in.now_ms = millis();

  board.enablePeripherals();
  delay(10);

  struct tm now = {};
  in.clock.valid = services.readTime(board, &now);
  if (in.clock.valid) {
    in.clock.hour = (uint8_t)now.tm_hour;
    in.clock.day = (uint8_t)now.tm_mday;
  }

#ifndef OFFLINE_TEST
  services.wakeModemSleep();
  if (WiFi.status() == WL_CONNECTED && services.syncConfig()) LogFire.log("sync: config error", 2);
#endif

  SwitchController switches(&services);
  in.master = switches.getMainSwitch();
  in.irrigation = switches.getIrrigationSystemSwitch();
  in.datalogging = switches.getDataloggingSwitch();

  readZones(in);

  LogFire.log(
    String("wake ") +
    (in.clock.valid ? String(now.tm_hour) + ":" + (now.tm_min < 10 ? "0" : "") + String(now.tm_min) : String("--:--")) +
    " main=" + String(in.master) +
    " irrig=" + String(in.irrigation) +
    " data=" + String(in.datalogging) +
    " zones=" + String(in.zones.size()) + (in.configReadable ? "" : " (config unreadable)") +
    " duty=" + String(logic.duty().zones().size()) +
    " heap=" + String(ESP.getFreeHeap()) + "B", 0);
  return in;
}

// Fills in.zones from plantConfig in document order and builds a controller for every zone that verifies.
void WakeCycle::readZones(WakeInputs& in) {
  zones.clear();
  in.zones.clear();
  in.configReadable = false;

  const String path = String(IRRIG_CONFIG_PATH) + String(JSON_SUFFIX);
  DynamicJsonDocument doc = services.readConfigFile(path.c_str());
  if (!doc.is<JsonObject>()) return;   // WakeLogic logs the unreadable config

  JsonObject groups = doc.as<JsonObject>();
  // "checksum" is bookkeeping, not a group — don't count it against the limit
  const size_t count = groups.size() - (groups.containsKey("checksum") ? 1 : 0);
  if (count > max_groups) {
    LogFire.log("zones: too many groups=" + String(count) + ", max " + String(max_groups), 3);
    return;
  }
  in.configReadable = true;

  for (JsonPair group : groups) {
    if (strcmp(group.key().c_str(), "checksum") == 0) continue;
    JsonObject data = group.value().as<JsonObject>();

    ZoneView zone;
    zone.key = group.key().c_str();
    IrrigationController controller(board);
    zone.loaded = controller.loadScheduleConfig(group);
    zone.name = zone.loaded ? controller.getName() : (data["pn"] | "");
    zone.active = data["ps"].as<int>() != 0;
    zone.outputMask = controller.outputMask();
    const uint8_t hour = in.clock.hour;
    zone.dueThisHour = in.clock.valid && hour < 24 && (data["wt"].as<uint32_t>() & (1UL << hour));
    zone.scheduledSeconds = scheduledSeconds(data);

    if (zone.loaded) zones.push_back({zone.key, controller});
    in.zones.push_back(zone);
  }
}

void WakeCycle::claimManual(const WakeInputs& in) {
  const std::vector<std::string> keys = logic.claimableZones(in);
#ifndef OFFLINE_TEST
  if (!keys.empty() && WiFi.status() == WL_CONNECTED) {
    claimRequests(in, keys);
    return;
  }
#endif
  logic.wantsOpenForClaim(in, false);
  storeMarkerIfDirty();
}

// Claims the exact server requests for claimable zones. Duty is only added for ids the server confirms cleared,
// and only once the open marker is on SPIFFS, so a stale or unconfirmed request can never energize a valve.
void WakeCycle::claimRequests(const WakeInputs& in, const std::vector<std::string>& keys) {
  const String webPath = String(WEB_PREFIX) + "?deviceName=" + DEVICE_NAME + "&fileType=overrideConfig";
  DynamicJsonDocument overrideDoc = services.getJSONConfig(SERVER, NODERED_PORT, webPath.c_str());

  DynamicJsonDocument clearDoc(CONF_FILE_SIZE);
  clearDoc["deviceName"] = DEVICE_NAME;
  JsonObject requests = clearDoc.createNestedObject("requests");
  if (overrideDoc.is<JsonObject>()) {
    for (const std::string& key : keys) {
      JsonObject entry = overrideDoc[key.c_str()].as<JsonObject>();
      const char* id = entry["id"] | "";
      if (entry["active"].as<int>() != 1 || !id[0] || entry["duration"].as<long>() <= 0) continue;
      requests[key.c_str()] = id;
    }
  }

  const bool claimable = requests.size() > 0 && !clearDoc.overflowed();
  logic.wantsOpenForClaim(in, claimable);
  storeMarkerIfDirty();
  if (!claimable || !logic.claimsAllowed()) return;

  String clearPayload;
  serializeJson(clearDoc, clearPayload);
  String response;
  DynamicJsonDocument clearResult(CONF_FILE_SIZE);
  if (!services.postJSON(SERVER, NODERED_PORT, "/bewae/clear-override", clearPayload, response) ||
      deserializeJson(clearResult, response) ||
      !clearResult["cleared"].is<JsonObject>()) {
    LogFire.log("override: claim could not be confirmed", 2);
    return;
  }

  for (JsonPair claim : clearResult["cleared"].as<JsonObject>()) {
    const char* key = claim.key().c_str();
    const char* requested = requests[key] | "";
    const char* id = claim.value() | "";
    if (!id[0] || strcmp(id, requested) != 0) continue;

    const long duration = overrideDoc[key]["duration"].as<long>();
    logic.manualClaimed(in, key, (uint16_t)std::min<long>(std::max<long>(duration, 0), UINT16_MAX));
  }
}

void WakeCycle::runPass(const WakeInputs& in) {
  bool railsOn = false;
  while (std::optional<Pulse> pulse = logic.nextPulse(in, millis())) {
    // Only when a pulse follows, as before the refactor: sensing may have turned the rails off.
    if (!railsOn) {
      board.enablePeripherals();
      railsOn = true;
    }
    IrrigationController* zone = controller(pulse->key);
    // A missing controller or changed outputs cannot happen after reconcile(); refusing keeps it harmless if it does.
    if (zone && zone->outputMask() == pulse->outputMask && zone->pulse(pulse->seconds)) {
      logic.pulseDone(*pulse, millis());
    } else {
      logic.pulseRefused(*pulse, millis());
    }
    flushLog();   // all outputs are off again here
  }
}

IrrigationController* WakeCycle::controller(const std::string& key) {
  for (LoadedZone& zone : zones) {
    if (zone.key == key) return &zone.controller;
  }
  return nullptr;
}

void WakeCycle::queueReports(const std::vector<Finished>& done) {
  if (!kQueueReports) return;
  const uint32_t epoch = epochOrZero((int64_t)time(nullptr));
  uint16_t seq = 0;
  for (const Finished& zone : done) {
    if (!reports.push({zone.name, zone.delivered_s, epoch, seq++})) {
      LogFire.log("water: report queue full, oldest report dropped", 2);
    }
  }
}

void WakeCycle::flushReports() {
  if (reports.empty() || WiFi.status() != WL_CONNECTED) return;
  const size_t sent = reports.flush([this](const Report& report) {
    // Measurement = group name (own series per group), field = "watering", value = seconds.
    return services.pubInfluxData(&influx, String(report.name.c_str()), String("watering"), (float)report.seconds,
                                  timestampNs(report));
  });
  LogFire.log("water: " + String(sent) + " report(s) published, " + String(reports.size()) + " still queued", 1);
}

// Writes exactly the marker it reports back, so WakeLogic always knows what is on SPIFFS.
void WakeCycle::storeMarkerIfDirty() {
  if (!logic.markerDirty()) return;
  const Marker marker = logic.desiredMarker();
  DynamicJsonDocument doc(kMarkerDocSize);
  encodeMarker(marker, doc);
  logic.markerStored(marker, services.writeRuntimeConfig(doc));
}

void WakeCycle::sleep(const SleepPlan& plan) {
  // During a cycle the rails stay on, as before the refactor (D10).
  const bool dutyPending = !logic.duty().idle();
  LogFire.log("sleep: " + String(plan.sleep_ms / 1000UL) + "s" + (dutyPending ? " (cycle open)" : ""), 1);
  // Wi-Fi goes off before every sleep. A connection kept across a manual light sleep was dead after the
  // wake on the bench, so the sync failed and Master off could not stop a running cycle.
  services.disableWiFi();
  if (!dutyPending) {
    board.disablePeripherals();
    board.prepareSleep();
  }
  Serial.flush();

#ifdef OFFLINE_TEST
  // No radio: delay() keeps the serial output of the bench run alive.
  delay(plan.sleep_ms);
#else
  const uint32_t start = millis();
  for (uint32_t elapsed = 0; elapsed < plan.sleep_ms; elapsed = millis() - start) {
    const uint32_t step = std::min<uint32_t>(plan.sleep_ms - elapsed, TIME_TO_SLEEP * 1000UL);
    esp_sleep_enable_timer_wakeup((uint64_t)step * 1000ULL);
    if (esp_light_sleep_start() != ESP_OK) delay(step);
  }
#endif
}

void WakeCycle::flushLog() {
  for (const LogLine& line : logic.drainLog()) LogFire.log(String(line.text.c_str()), line.level);
}
