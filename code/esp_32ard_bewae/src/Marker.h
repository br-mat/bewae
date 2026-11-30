////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// Marker: the watering state persisted in running.Json, {"v":2,"sched":{"h":8,"d":30},"open":false}.
// sched = the last scheduled hour that was evaluated with due zones, open = a cycle is in progress.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <ArduinoJson.h>

struct Marker {
  bool hasSched = false;
  uint8_t schedHour = 0, schedDay = 0;
  bool open = false;

  bool schedIs(uint8_t hour, uint8_t day) const {
    return hasSched && schedHour == hour && schedDay == day;
  }
  bool operator==(const Marker& other) const {
    return hasSched == other.hasSched && open == other.open &&
           (!hasSched || (schedHour == other.schedHour && schedDay == other.schedDay));
  }
  bool operator!=(const Marker& other) const { return !(*this == other); }
};

// Missing = an empty object (readRuntimeConfig() returns {} when no file exists).
// Anything that is not a valid v2 marker, including v1 files, is Unreadable.
enum class BootRead : uint8_t { Ok, Missing, Unreadable };

void encodeMarker(const Marker& marker, JsonDocument& doc);
BootRead decodeMarker(const JsonDocument& doc, Marker& marker);
