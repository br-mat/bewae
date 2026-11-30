#include "Marker.h"

void encodeMarker(const Marker& marker, JsonDocument& doc) {
  doc.clear();
  doc["v"] = 2;
  if (marker.hasSched) {
    JsonObject sched = doc.createNestedObject("sched");
    sched["h"] = marker.schedHour;
    sched["d"] = marker.schedDay;
  }
  doc["open"] = marker.open;
}

BootRead decodeMarker(const JsonDocument& doc, Marker& marker) {
  marker = Marker();
  if (!doc.is<JsonObjectConst>()) return BootRead::Unreadable;
  JsonObjectConst root = doc.as<JsonObjectConst>();
  if (root.size() == 0) return BootRead::Missing;

  if (!root["v"].is<int>() || root["v"].as<int>() != 2) return BootRead::Unreadable;
  if (!root["open"].is<bool>()) return BootRead::Unreadable;

  JsonVariantConst sched = root["sched"];
  if (!sched.isNull()) {
    if (!sched["h"].is<int>() || !sched["d"].is<int>()) return BootRead::Unreadable;
    const int hour = sched["h"].as<int>(), day = sched["d"].as<int>();
    if (hour < 0 || hour > 23 || day < 1 || day > 31) return BootRead::Unreadable;
    marker.hasSched = true;
    marker.schedHour = (uint8_t)hour;
    marker.schedDay = (uint8_t)day;
  }
  marker.open = root["open"].as<bool>();
  return BootRead::Ok;
}
