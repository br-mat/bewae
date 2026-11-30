////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2022
// see gitHub for author info
//
// This file contains the functionality for the IrrigationController class: loading and verifying one zone of
// plantConfig and running a single blocking pulse on its outputs.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include <IrrigationController.h>
#include <LogFire.h>

#include <array>

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// HARDWARE STRUCTS
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Live end of the last pulse per output. Independent of WakeLogic's own bookkeeping, so a logic bug there can
// never skip a cooldown. Zero-initialised, so the same minimum applies from startup.
static std::array<unsigned long, Board::maxOutputChannels> pinLastPulseEnd{};
static constexpr unsigned long pinCooldown =
    DRIVER_COOLDOWN > SOLENOID_COOLDOWN ? DRIVER_COOLDOWN : SOLENOID_COOLDOWN;

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// CLASS IrrigationController
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

IrrigationController::IrrigationController(Board& board) : board(board) {
  reset();
}

// Reads the JSON & assign member variables in the IrrigationController class.
// Returns false if the entry fails verification or has no driver pins.
bool IrrigationController::loadScheduleConfig(const JsonPair& groupPair) {
  JsonObject groupData = groupPair.value();

  bool verify = verifyScheduleConfig(groupPair, board);
  if (!verify) {
    IrrigationController::reset();
    return 0;
  }

  String groupName = groupData["pn"].as<String>();
  strncpy(this->name, groupName.c_str(), sizeof(this->name) - 1);
  this->name[sizeof(this->name) - 1] = '\0';  // Ensure null-termination

  JsonArray pinsArray = groupData["pp"].as<JsonArray>();
  driver_pins.clear(); // Clear the vector before populating it
  for (JsonVariant value : pinsArray) {
    driver_pins.push_back(value.as<int>());
  }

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
bool IrrigationController::verifyScheduleConfig(const JsonPair& groupPair, const Board& board) {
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
      if (pinNr < 0 || pinNr >= board.outputCount() || pinNr >= Board::maxOutputChannels) {
        LogFire.log("verify: group[" + String(gkey) + "] 'pp' pin " + String(pinNr) + " outside board output width " + String(board.outputCount()), 2);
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
  name[0] = '\0';
  driver_pins.clear(); // Clear the elements of driver_pins vector
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

uint32_t IrrigationController::outputMask() const {
  uint32_t mask = 0;
  for (unsigned int pin : this->driver_pins) {
    mask |= (1UL << pin);
  }
  return mask;
}

const char* IrrigationController::getName() const { return name; }
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool IrrigationController::pulse(int time_s) {
  // Function description: Controlls the watering procedure on valves and pump
  // Careful with interupts! To avoid unwanted flooding.
  // FUNCTION PARAMETER:
  // time_s      -- time in seconds, clamped to max_active_time_sec                     int
  //------------------------------------------------------------------------------------------------
  if (this->driver_pins.empty()) return false;

  // I3 hard guard: every output must have cooled down, measured live and wrap-safe.
  const unsigned long now = millis();
  for (unsigned int pin : this->driver_pins) {
    if (now - pinLastPulseEnd[pin] < pinCooldown) return false;
  }

  // check if time is within range
  time_s = max(0, time_s);
  time_s = min(time_s, max_active_time_sec);
  const unsigned long time_ms = (unsigned long)time_s * 1000UL;
  const uint32_t value = outputMask();

  // Last log before the outputs turn on: LogFire may do HTTP, which must never overlap a pulse (I2).
  LogFire.log("pulse: group \"" + String(this->name) + "\" outputs=0b" + String(value, BIN) + " for " +
              String(time_s) + "s", 1);

  // seting shiftregister to 0
  board.applyOutputs(0);

  // activate pins
  board.applyOutputs(value);

  delay(100); //balance load after pump switches on

  // set start point of active phase
  unsigned long activephase = millis();

  // IMPORTANT: wait until process finished, DO NOT manipulate shiftout pins,
  // use function with long runtime or long delays and be careful with interupts.
  // This could cause unexpected and unwanted behaviour
  while (millis() - activephase < time_ms) {
      delay(1);
  }

  // reset
  // seting shiftregister to 0
  board.applyOutputs(0);

  const unsigned long pulseEnd = millis();
  for (unsigned int pin : this->driver_pins) {
    pinLastPulseEnd[pin] = pulseEnd;
  }
  return true;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
