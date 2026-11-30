#include "WakePlanning.h"

#include <algorithm>

bool measurementDue(uint32_t now_ms, uint32_t anchor_ms, uint32_t interval_ms,
                    uint32_t tolerance_ms, bool master, bool datalogging) {
  if (!master || !datalogging) return false;
  const uint32_t threshold = interval_ms > tolerance_ms ? interval_ms - tolerance_ms : 0;
  return now_ms - anchor_ms >= threshold;
}

SleepPlan planSleep(std::optional<uint32_t> pulseIn_ms, uint32_t measurementIn_ms,
                    uint32_t longSleep_ms, uint32_t floor_ms, uint32_t shortSleepLimit_ms) {
  if (pulseIn_ms) {
    const uint32_t sleep = std::max(floor_ms, std::min(*pulseIn_ms, measurementIn_ms));
    return {sleep, sleep <= shortSleepLimit_ms};
  }
  return {std::max(floor_ms, std::min(longSleep_ms, measurementIn_ms)), false};
}
