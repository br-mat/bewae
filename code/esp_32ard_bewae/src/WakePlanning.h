////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// WakePlanning: when to measure and how long to sleep. Pure functions, durations in, durations out.
// All millis() values are compared as elapsed time (now - then, unsigned), so the 49.7-day wrap is harmless.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <optional>

// Anchor = start of the last measurement. Due once (now - anchor) >= interval - tolerance,
// so a slightly early wake still measures instead of sleeping again briefly.
bool measurementDue(uint32_t now_ms, uint32_t anchor_ms, uint32_t interval_ms,
                    uint32_t tolerance_ms, bool master, bool datalogging);

struct SleepPlan {
  uint32_t sleep_ms;
  bool keepWifi;   // only "skip disableWiFi()"; connections do not survive light sleep
};

// pulseIn_ms is empty if no pulse is possible later.
SleepPlan planSleep(std::optional<uint32_t> pulseIn_ms, uint32_t measurementIn_ms,
                    uint32_t longSleep_ms, uint32_t floor_ms, uint32_t shortSleepLimit_ms);
