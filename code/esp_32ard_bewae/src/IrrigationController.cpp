////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2022
// see gitHub for author info
//
// This file contains the functionality for the IrrigationController class, which is responsible for managing and
// controlling an irrigation system. It includes functions for creating and configuring irrigation controllers,
// updating the controller based on current conditions, and determining when it is time to water.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include <IrrigationController.h>
#include <LogFire.h>

#include <array>

//#define DEBUG

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// HARDWARE STRUCTS
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static std::array<unsigned long, HW_BOARD::outputWidth> pinLastPulseEnd{};
static constexpr unsigned long pinCooldown =
    DRIVER_COOLDOWN > SOLENOID_COOLDOWN ? DRIVER_COOLDOWN : SOLENOID_COOLDOWN;

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// CLASS IrrigationController
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// DEFAULT Constructor seting an empty class
IrrigationController::IrrigationController()
    : is_set(false), timetable(0), watering(0), water_time(0), weather_multiplier(1.0f), override_mode(false), name("NV") {
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// DEFAULT Destructor free up dynamic allocated memory
IrrigationController::~IrrigationController() {
  // No need to delete[] driver_pins as it is handled automatically by std::vector
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Function:
// check if hardware is ready for watering, returns:
// - (time in sec) allowed time to be active
// - -1 if the system is not ready to water
// - 0 if group is not configured at that time or in error case
int IrrigationController::readyToWater() {
// INPUT: currentHour int of full hour
//        currentDay int of day of month

  if (!this->is_set) return 0;
  if (this->watering == 0) return 0;

  const unsigned long now = millis();
  for (unsigned int pin : this->driver_pins) {
    const unsigned long elapsed = now - pinLastPulseEnd[pin];
    if (elapsed < pinCooldown) {
      LogFire.log("group \"" + String(this->name) + "\": cooldown pin=" + String(pin) + " waited=" + String(elapsed / 1000) + "s", 0);
      return -1;
    }
  }

  if (this->watering <= 0) return 0;

  int remainingTime = min(this->watering, max_active_time_sec);
  remainingTime = max(remainingTime, (int)0);
  return remainingTime;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Reads the JSON & assign member variables in the IrrigationController class.
// Returns true if the file was read and parsed successfully, false if the file path is invalid or if there is an error reading or parsing the file.
bool IrrigationController::loadScheduleConfig(const JsonPair& groupPair) {
  JsonObject groupData = groupPair.value();

  bool verify = verifyScheduleConfig(groupPair);
  if (!verify) {
    IrrigationController::reset();
    return 0;
  }

  this->key = groupPair.key().c_str(); // Get the key from the JsonPair

  String groupName = groupData["pn"].as<String>();
  strncpy(this->name, groupName.c_str(), sizeof(this->name) - 1);
  this->name[sizeof(this->name) - 1] = '\0';  // Ensure null-termination

  // Extract the values from the groupData object
  this->is_set = bool(groupData["ps"].as<int16_t>());
  this->timetable = groupData["wt"].as<uint32_t>();
  this->water_time = groupData["pw"].as<int16_t>();
  JsonArray pinsArray = groupData["pp"].as<JsonArray>();
  driver_pins.clear(); // Clear the vector before populating it
  // Access the "vpins" array and populate the vector
  for (JsonVariant value : pinsArray) {
    driver_pins.push_back(value.as<int>());
  }
  this->plant_size = groupData["pls"].as<int16_t>();
  this->pot_size = groupData["pts"].as<int16_t>();

  // Weather multiplier (optional, default 1.0 for backward compatibility)
  if (groupData.containsKey("wm")) {
    this->weather_multiplier = constrain(groupData["wm"].as<float>(), 0.0f, 2.0f);
  } else {
    this->weather_multiplier = 1.0f;
  }

  loadDuty(this->key);

  // verify instance safety
  if (driver_pins.empty()) {
    LogFire.log("init: group \"" + String(this->name) + "\" has no driver pins (pp), resetting", 3);
    IrrigationController::reset();
    return 0;
  }

  // return true if everything was ok
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Verify Configfile
bool IrrigationController::verifyScheduleConfig(const JsonPair& groupPair) {
  JsonObject groupData = groupPair.value();
  const char* gkey = groupPair.key().c_str();

  if (!groupData.containsKey("pn") || !groupData["pn"].is<String>() || groupData["pn"].as<String>().length() == 0) {
    LogFire.log("verify: group[" + String(gkey) + "] 'pn' missing/empty", 2);
    return false;
  }

  if (!groupData.containsKey("ps") || !groupData["ps"].is<int>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'ps' missing/invalid", 2);
    return false;
  }

  if (!groupData.containsKey("pw") || !groupData["pw"].is<uint32_t>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'pw' missing/invalid", 2);
    return false;
  }

  if (!groupData.containsKey("wt") || !groupData["wt"].is<uint32_t>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'wt' missing/invalid", 2);
    return false;
  }

  if (!groupData.containsKey("pp") || !groupData["pp"].is<JsonArray>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'pp' missing/not array", 2);
    return false;
  } else {
    JsonArray pinsArray = groupData["pp"].as<JsonArray>();
    if (pinsArray.size() == 0) {
      LogFire.log("verify: group[" + String(gkey) + "] 'pp' array empty", 2);
      return false;
    }
    for (JsonVariant pin : pinsArray) {
      if (!pin.is<int>()) {
        LogFire.log("verify: group[" + String(gkey) + "] 'pp' non-int element", 2);
        return false;
      }
      int pinNr = pin.as<int>();
      if (pinNr < 0 || pinNr >= HW_BOARD::outputWidth) {
        LogFire.log("verify: group[" + String(gkey) + "] 'pp' pin " + String(pinNr) + " outside board output width " + String(HW_BOARD::outputWidth), 2);
        return false;
      }
    }
  }

  if (!groupData.containsKey("pls") || !groupData["pls"].is<float>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'pls' missing/invalid", 2);
    return false;
  }

  if (!groupData.containsKey("pts") || !groupData["pts"].is<float>()) {
    LogFire.log("verify: group[" + String(gkey) + "] 'pts' missing/invalid", 2);
    return false;
  }

  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Resets all member variables to their default values
void IrrigationController::reset() {
  is_set = false;
  timetable = 0;
  watering = 0;
  water_time = 0;
  weather_multiplier = 1.0f;
  override_mode = false;
  watered_seconds = 0;
  due_this_cycle = false;
  state_logged = false;
  driver_pins.clear(); // Clear the elements of driver_pins vector
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int IrrigationController::getWateredSeconds() const { return watered_seconds; }

bool IrrigationController::wasDueThisCycle() const { return due_this_cycle; }

const char* IrrigationController::getName() const { return name; }
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void IrrigationController::activate(int time_s) {
  // Function description: Controlls the watering procedure on valves and pump
  // Careful with interupts! To avoid unwanted flooding.
  // FUNCTION PARAMETER:
  // time        -- time in seconds, max 40 seconds                                    int
  //------------------------------------------------------------------------------------------------
  // check if time is within range
  time_s = max(0, time_s);
  time_s = min(time_s, max_active_time_sec);

  unsigned long time_ms = (unsigned long)time_s * 1000UL;
  if (time_ms > (unsigned long)max_active_time_sec * 1000UL){
    time_ms = (unsigned long)max_active_time_sec * 1000UL;
    LogFire.log("activate: time clamped to max " + String(max_active_time_sec) + "s", 1);
  }

  // seting shiftregister to 0
  HWHelper.shiftvalue(0, HW_BOARD::outputWidth, INVERT_SHIFTOUT);

  // perform actual function
  unsigned long value = 0;  // Initialize the value to 0
  for (unsigned int pin : this->driver_pins) {
    value |= (1UL << pin);
  }

  LogFire.log("activate: group \"" + String(this->name) + "\" shiftout=0b" + String(value, BIN) + " time=" + String(time_ms) + "ms", 0);

  // activate pins
  HWHelper.shiftvalue(value, HW_BOARD::outputWidth, INVERT_SHIFTOUT);

  delay(100); //balance load after pump switches on

  // set start point of active phase
  unsigned long activephase = millis();
  
  // IMPORTANT: wait until process finished, DO NOT manipulate shiftout pins,
  // use function with long runtime or long delays and be careful with interupts.
  // This could cause unexpected and unwanted behaviour
  while (millis() - activephase < time_ms) {
      // perform other functions here
      delay(1);
  }

  // reset
  // seting shiftregister to 0
  HWHelper.shiftvalue(0, HW_BOARD::outputWidth, INVERT_SHIFTOUT);

  const unsigned long pulseEnd = millis();
  for (unsigned int pin : this->driver_pins) {
    pinLastPulseEnd[pin] = pulseEnd;
  }
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Public function: Handling watering process calling related functionality, seting variables saving config
int IrrigationController::watering_task_handler(const struct tm& localTime) {
  // Function description: Starts the irrigation procedure after checking if the hardware is ready
  // FUNCTION PARAMETER:
  // localTime - current time struct, read once by caller and shared across all groups (avoids N I2C reads)
  // returns - int 1 if not finished and 0 if finished
  // call this function every iteration of the watering loop to advance the group's watering state
  uint8_t hour = localTime.tm_hour, day = localTime.tm_mday;

  if(!this->is_set){
    LogFire.log("group \"" + String(this->name) + "\": not configured, skip", 0);
    return 0;
  }

  // Manual override: combination with scheduled is handled at detection time (checkOverrides),
  // not here. watering already holds the correct combined or override-only duration.
  if (this->override_mode) {
    this->due_this_cycle = true;   // manual run: always worth reporting
    // watering_task_handler() runs once per iteration of the watering loop, so this
    // would otherwise repeat identically on every cooldown retry (5x for one 9s run
    // after a reboot) — and each repeat is a real HTTP round trip to LogFire.
    if (!this->state_logged) {
      LogFire.log("group \"" + String(this->name) + "\": override=" + String(this->watering) + "s", 1);
      this->state_logged = true;
    }
  } else {
    // check if group is set for this hour
    bool correcthour = (hour < 24) && ((this->timetable & (1UL << hour)) != 0);
    if(!correcthour){
      if (!this->state_logged) {   // once per cycle, not once per watering-loop retry
        LogFire.log("group \"" + String(this->name) + "\": skip (not scheduled h=" + String(hour) + ")", 0);
        this->state_logged = true;
      }
      return 0;
    }

    // look for new hour and update runtimevariables
    bool timechange = (this->lastDay != day) || (this->lastHour != hour);
    if(timechange){
      this->lastDay = day;
      this->lastHour = hour;
      // Scheduled for this hour and not yet run: report the outcome even if the
      // weather multiplier suppresses it to 0, otherwise "it rained" is
      // indistinguishable from "the device was offline" in the data.
      this->due_this_cycle = true;

      // pw comes from the web config and wm from the Pi — clamp the product so neither
      // a mis-typed duration nor a bad multiplier can start a marathon watering run
      this->watering = clampDuty((int)(this->water_time * this->weather_multiplier));
      if (this->watering == 0 && !saveDuty(0)) {
        LogFire.log("group \"" + String(this->name) + "\": could not record skipped schedule", 3);
      }
      LogFire.log("group \"" + String(this->name) + "\": wm=" + String(this->weather_multiplier, 2) + " base=" + String(this->water_time) + "s -> " + String(this->watering) + "s", 1);
    }
  }

  // get info if system is allowed to water
  int active_time = readyToWater();

  if (active_time == 0) {
    // Say why. Without this the "already watered this hour" case is completely
    // silent, and the log cannot answer "did this group water or not?".
    if (this->watering == 0 && !this->state_logged) {
      LogFire.log("group \"" + String(this->name) + "\": nothing due (last run h="
                  + String(this->lastHour) + " d=" + String(this->lastDay) + ")", 0);
      this->state_logged = true;
    }
    return 0;
  }

  if (active_time < 0) {
    return 1;
  }

  if (active_time > 0) {
    const int remaining = this->watering - active_time;
    if (!saveDuty(remaining)) {
      LogFire.log("group \"" + String(this->name) + "\": saveDuty failed, pulse skipped", 3);
      return 0;
    }
    this->watering = remaining;

    // Log just before solenoids open — WiFi managed by Phase 4 caller
    {
      String pins = "";
      for (int pin : this->driver_pins) {
        if (pins.length()) pins += ",";
        pins += String(pin);
      }
      LogFire.log("group \"" + String(this->name) + "\": activate pins=[" + pins + "] for " + String(active_time) + "s", 1);
    }

    // Activate watering process
    activate(active_time);
    this->watered_seconds += active_time;  // accumulate across pulses, reported after the loop

  }

  if(watering == 0){
    LogFire.log("group \"" + String(this->name) + "\": done", 1);
    return 0;
  }

  return 1; // not finished
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void IrrigationController::loadDuty(const char* objkey) {
  DynamicJsonDocument jsonDoc = HWHelper.readRuntimeConfig();
  JsonObject group = jsonDoc[objkey].as<JsonObject>();
  JsonArray lastRun = group["up"].as<JsonArray>();
  this->override_mode = group["ovr"].as<int>() == 1;
  this->watering = clampDuty(group["dty"].as<int>());
  this->lastHour = lastRun[0].as<uint8_t>();
  this->lastDay = lastRun[1].as<uint8_t>();
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Last line of defence against a corrupted or absurd running.Json duty value:
// activate() caps a single pulse, this caps the total a group may still owe.
int IrrigationController::clampDuty(int seconds) {
  if (seconds <= 0) return 0;
  if (seconds > max_total_water_time_sec) {
    LogFire.log("group \"" + String(this->name) + "\": duty " + String(seconds)
                + "s exceeds max " + String(max_total_water_time_sec) + "s, clamped", 2);
    return max_total_water_time_sec;
  }
  return seconds;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool IrrigationController::saveDuty(int remaining) {
  DynamicJsonDocument jsonDoc = HWHelper.readRuntimeConfig();
  if (!jsonDoc.is<JsonObject>()) return false;

  jsonDoc[this->key]["dty"] = remaining;
  jsonDoc[this->key].remove("up");
  JsonArray lastRun = jsonDoc[this->key].createNestedArray("up");
  lastRun.add(this->lastHour);
  lastRun.add(this->lastDay);
  if (remaining == 0) jsonDoc[this->key].remove("ovr");

  return HWHelper.writeRuntimeConfig(jsonDoc);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
