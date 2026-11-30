#include "WakeLogic.h"

#include <algorithm>

static std::string zoneLabel(const std::string& name) { return "zone \"" + name + "\""; }

static std::string hourLabel(uint8_t hour, uint8_t day) {
  return "h=" + std::to_string(hour) + " d=" + std::to_string(day);
}

static std::string markerLabel(const Marker& marker) {
  return std::string("{sched:") + (marker.hasSched ? hourLabel(marker.schedHour, marker.schedDay) : "none") +
         ", open:" + (marker.open ? "true" : "false") + "}";
}

WakeLogic::WakeLogic(const Limits& limits, uint32_t boot_ms)
    : limits(limits), ledger(limits.maxTotalSeconds, limits.maxPulseSeconds) {
  lastPulseEnd.fill(boot_ms);
}

BootReport WakeLogic::onBoot(BootRead read, const Marker& stored) {
  switch (read) {
    case BootRead::Ok:
      confirmed = stored;
      desiredSched = stored;
      // The marker moves on with the next evaluated hour; the history keeps this one for a clock step back.
      if (stored.hasSched) rememberHour(Hour{stored.schedHour, stored.schedDay});
      // The desired marker derives open:false from the empty ledger, so an open marker gets closed.
      return stored.open ? BootReport::Interrupted : BootReport::Normal;
    case BootRead::Missing:
      return BootReport::Normal;
    case BootRead::Unreadable:
      break;
  }
  markerUnreadable = true;
  return BootReport::Unreadable;
}

HourResult WakeLogic::applyWake(const WakeInputs& in) {
  wake_ms = in.now_ms;
  pulsedThisPass.clear();
  HourResult result = HourResult::NotEvaluated;

  // a) Emergency stop. Reports and closing the marker still follow in finishPass().
  if (!switchesOn(in)) ledger.cancelAll(CancelReason::SwitchOff);

  // b) Runs before the config check, so an unreadable config cannot keep duty alive forever.
  if (ledger.stalled(in.now_ms, limits.stallMs)) {
    log(2, "duty stalled: no pulse for " + std::to_string(limits.stallMs / 60000) + " min, cycle cancelled");
    ledger.cancelAll(CancelReason::Stalled);
  }

  const Hour now{in.clock.hour, in.clock.day};
  if (in.clock.valid) {
    if (lastClockHour && *lastClockHour != now && !ledger.idle()) {
      log(2, "cycle continues into " + hourLabel(now.hour, now.day));
    }
    lastClockHour = now;
    // Blocking adds nothing, so it applies whatever the switches and config say.
    if (markerUnreadable) {
      markerUnreadable = false;
      // The stored hour is lost, and this first valid reading may be an hour off (a failed RTC read),
      // so the hours either side are blocked too. Otherwise the hour that last ran could run again.
      blockAround(now);
      desiredSched = Marker();
      desiredSched.hasSched = true;
      desiredSched.schedHour = now.hour;
      desiredSched.schedDay = now.day;
      log(3, "marker unreadable: " + hourLabel(now.hour, now.day) +
                 " and the hours either side blocked, no scheduled watering");
      result = HourResult::Blocked;
    }
  }

  // Held runs only live while their hour can still be evaluated.
  if (!held.empty()) {
    if (!switchesOn(in)) dropHeld("switch off");
    else if (!in.clock.valid) dropHeld("clock invalid");
    else if (!in.configReadable) dropHeld("config unreadable");
    else if (heldHour != now) dropHeld("hour passed");
  }

  // c)
  if (!in.configReadable) {
    log(3, "plantConfig unreadable: no reconcile, evaluation, claims or pulses");
    return result;
  }

  // d)
  ledger.reconcile(in.zones);

  // e)
  if (result == HourResult::Blocked || !switchesOn(in) || !in.clock.valid) return result;
  if (confirmed.schedIs(now.hour, now.day) || hourEvaluated(now)) return HourResult::AlreadyDone;

  // A retry after a failed marker write rebuilds the runs from the current zones, so a config change
  // in between (outputs, ps, pw) is never committed with stale data (D4).
  const bool retry = !held.empty();
  held.clear();
  for (const ZoneView& zone : in.zones) {
    if (zone.loaded && zone.active && zone.dueThisHour) held.push_back({zone, zone.scheduledSeconds});
  }
  if (held.empty()) {
    if (retry) desiredSched = confirmed;
    rememberHour(now);
    return HourResult::NoDueZone;
  }
  heldHour = now;
  desiredSched = Marker();
  desiredSched.hasSched = true;
  desiredSched.schedHour = now.hour;
  desiredSched.schedDay = now.day;
  if (!retry) log(1, hourLabel(now.hour, now.day) + ": " + std::to_string(held.size()) + " zone(s) due");
  return HourResult::WaitingForMarker;
}

void WakeLogic::dropHeld(const char* why) {
  log(2, hourLabel(heldHour.hour, heldHour.day) + ": " + std::to_string(held.size()) +
             " scheduled run(s) dropped before start (" + why + "), marker was never stored");
  held.clear();
  desiredSched = confirmed;
}

bool WakeLogic::heldHasDuty() const {
  for (const HeldRun& run : held) {
    if (run.seconds > 0) return true;
  }
  return false;
}

Marker WakeLogic::desiredMarker() const {
  Marker marker = desiredSched;
  marker.open = !ledger.idle() || heldHasDuty() || claimOpen;
  return marker;
}

void WakeLogic::markerStored(const Marker& written, bool ok) {
  if (!ok) {
    log(3, "marker write failed " + markerLabel(written) + ", retry next wake");
    return;
  }
  confirmed = written;
  if (held.empty() || !written.schedIs(heldHour.hour, heldHour.day)) return;
  if (heldHasDuty() && !written.open) return;

  for (const HeldRun& run : held) {
    const ZoneDuty* existing = ledger.find(run.zone.key);
    if (existing && existing->scheduled_s > 0) {
      log(2, zoneLabel(run.zone.name) + ": new run " + std::to_string(run.seconds) + "s while " +
                 std::to_string(existing->scheduled_s) + "s scheduled remain, keeping the larger");
    }
    const uint16_t dropped = ledger.scheduleRun(run.zone, run.seconds, wake_ms);
    log(1, zoneLabel(run.zone.name) + ": scheduled " + std::to_string(run.seconds) + "s");
    if (dropped) {
      log(2, zoneLabel(run.zone.name) + ": " + std::to_string(dropped) + "s dropped by the " +
                 std::to_string(limits.maxTotalSeconds) + "s cap");
    }
  }
  rememberHour(heldHour);
  held.clear();
}

void WakeLogic::blockAround(const Hour& now) {
  rememberHour(now);
  // The clock gives only the day of the month, so across a month end the neighbour's day is unknown:
  // every day it could be is blocked. The ring is empty here (nothing is remembered before the first
  // valid clock), so the extra entries push nothing out.
  if (now.hour > 0) {
    rememberHour(Hour{(uint8_t)(now.hour - 1), now.day});
  } else if (now.day > 1) {
    rememberHour(Hour{23, (uint8_t)(now.day - 1)});
  } else {
    for (uint8_t day = 28; day <= 31; ++day) rememberHour(Hour{23, day});
  }
  if (now.hour < 23) {
    rememberHour(Hour{(uint8_t)(now.hour + 1), now.day});
  } else {
    if (now.day < 31) rememberHour(Hour{0, (uint8_t)(now.day + 1)});
    if (now.day >= 28) rememberHour(Hour{0, 1});
  }
}

void WakeLogic::rememberHour(const Hour& hour) {
  if (hourEvaluated(hour)) return;
  recentHours[recentNext] = hour;
  recentNext = (recentNext + 1) % kRecentHours;
  recentCount = std::min(recentCount + 1, kRecentHours);
}

bool WakeLogic::hourEvaluated(const Hour& hour) const {
  for (size_t i = 0; i < recentCount; ++i) {
    if (recentHours[i] == hour) return true;
  }
  return false;
}

std::vector<std::string> WakeLogic::claimableZones(const WakeInputs& in) const {
  std::vector<std::string> keys;
  // Until a valid clock has blocked the hour, a claim's marker write would erase the unreadable file
  // without recording that block, so a reboot could then water the hour again (I5, I6).
  if (!switchesOn(in) || !in.configReadable || markerUnreadable) return keys;
  for (const ZoneView& zone : in.zones) {
    if (zone.loaded && zone.active && !ledger.manualBusy(zone.key)) keys.push_back(zone.key);
  }
  return keys;
}

bool WakeLogic::wantsOpenForClaim(const WakeInputs& in, bool requestClaimable) {
  claimOpen = requestClaimable && !claimableZones(in).empty();
  return claimOpen;
}

uint16_t WakeLogic::manualClaimed(const WakeInputs& in, const std::string& key, uint16_t seconds) {
  const std::vector<std::string> keys = claimableZones(in);
  const ZoneView* zone = nullptr;
  for (const ZoneView& candidate : in.zones) {
    if (candidate.key == key) zone = &candidate;
  }
  if (!zone || !confirmed.open || std::find(keys.begin(), keys.end(), key) == keys.end()) {
    log(3, "manual request for group " + key + " not claimable, " + std::to_string(seconds) + "s dropped");
    return seconds;
  }
  const uint16_t dropped = ledger.addManual(*zone, seconds, wake_ms);
  claimOpen = false;   // the duty keeps the marker open from here
  log(1, zoneLabel(zone->name) + ": manual " + std::to_string(seconds) + "s claimed");
  if (dropped) {
    log(2, zoneLabel(zone->name) + ": " + std::to_string(dropped) + "s dropped by the " +
               std::to_string(limits.maxTotalSeconds) + "s cap");
  }
  return dropped;
}

uint32_t WakeLogic::cooldownLeft(uint32_t mask, uint32_t now_ms) const {
  uint32_t left = 0;
  for (size_t output = 0; output < lastPulseEnd.size(); ++output) {
    if (!(mask & (1UL << output))) continue;
    const uint32_t elapsed = now_ms - lastPulseEnd[output];
    if (elapsed < limits.cooldownMs) left = std::max(left, limits.cooldownMs - elapsed);
  }
  return left;
}

void WakeLogic::stamp(uint32_t mask, uint32_t when_ms) {
  for (size_t output = 0; output < lastPulseEnd.size(); ++output) {
    if (mask & (1UL << output)) lastPulseEnd[output] = when_ms;
  }
}

bool WakeLogic::pulsePossible(const WakeInputs& in) const {
  return switchesOn(in) && in.configReadable && confirmed.open && !ledger.idle();
}

std::optional<Pulse> WakeLogic::nextPulse(const WakeInputs& in, uint32_t now_ms) {
  if (!pulsePossible(in)) return std::nullopt;
  // Of the zones that are ready now, the one that waited longest goes first (never pulsed before
  // pulsed, then config order). Zones sharing an output such as a pump therefore take turns instead
  // of one finishing before the other starts. Each zone pulses at most once per pass.
  const ZoneDuty* best = nullptr;
  for (const ZoneView& zone : in.zones) {
    const ZoneDuty* duty = ledger.find(zone.key);
    if (!duty || cooldownLeft(duty->outputMask, now_ms) > 0) continue;
    if (std::find(pulsedThisPass.begin(), pulsedThisPass.end(), duty->key) != pulsedThisPass.end()) continue;
    if (!best) {
      best = duty;
    } else if (best->pulsed && (!duty->pulsed || now_ms - duty->lastPulse_ms > now_ms - best->lastPulse_ms)) {
      best = duty;
    }
  }
  if (!best) return std::nullopt;
  pulsedThisPass.push_back(best->key);
  return Pulse{best->key, best->name, best->outputMask, ledger.nextPulseSeconds(best->key)};
}

void WakeLogic::pulseDone(const Pulse& pulse, uint32_t end_ms) {
  stamp(pulse.outputMask, end_ms);
  ledger.recordPulse(pulse.key, pulse.seconds, end_ms);
}

void WakeLogic::pulseRefused(const Pulse& pulse, uint32_t now_ms) {
  stamp(pulse.outputMask, now_ms);
  log(3, zoneLabel(pulse.name) + ": pulse refused by the cooldown guard, " + std::to_string(pulse.seconds) +
             "s not delivered, cooldown restarted");
}

std::vector<Finished> WakeLogic::finishPass() {
  // claimOpen is not reset here: a request the server keeps listing but never confirms would otherwise
  // write open and closed on every wake. It ends with a claim, or when no request is claimable any more.
  std::vector<Finished> done = ledger.drainFinished();
  for (const Finished& zone : done) {
    if (zone.reason == CancelReason::None) {
      log(1, zoneLabel(zone.name) + ": done, " + std::to_string(zone.delivered_s) + "s");
    } else {
      log(2, zoneLabel(zone.name) + ": cancelled (" + cancelReasonName(zone.reason) + "), delivered " +
                 std::to_string(zone.delivered_s) + "s, " + std::to_string(zone.undelivered_s) + "s not delivered");
    }
  }
  return done;
}

bool WakeLogic::measurementDue(const WakeInputs& in) const {
  if (!measuredOnce) return in.master && in.datalogging;
  return ::measurementDue(in.now_ms, measureAnchor, limits.measureIntervalMs, limits.measureToleranceMs,
                          in.master, in.datalogging);
}

void WakeLogic::measured(uint32_t start_ms) {
  // A reading taken late (it fell due during a pulse) advances the anchor by one interval, so the grid
  // stays put. An early one (inside the tolerance) restarts it at the wake instead: advancing would put
  // the anchor in the future and cause a second reading. So does the first reading or a long gap.
  const uint32_t elapsed = start_ms - measureAnchor;
  if (measuredOnce && elapsed >= limits.measureIntervalMs && elapsed < 2 * limits.measureIntervalMs) {
    measureAnchor += limits.measureIntervalMs;
  } else {
    measureAnchor = start_ms;
  }
  measuredOnce = true;
}

SleepPlan WakeLogic::sleepPlan(const WakeInputs& in, uint32_t now_ms) const {
  std::optional<uint32_t> pulseIn;
  if (pulsePossible(in)) {
    for (const ZoneDuty& duty : ledger.zones()) {
      const uint32_t left = cooldownLeft(duty.outputMask, now_ms);
      pulseIn = pulseIn ? std::min(*pulseIn, left) : left;
    }
  }

  uint32_t measurementIn = limits.longSleepMs;
  if (in.master && in.datalogging) {
    const uint32_t elapsed = now_ms - measureAnchor;
    measurementIn = !measuredOnce || elapsed >= limits.measureIntervalMs ? 0 : limits.measureIntervalMs - elapsed;
  }
  return planSleep(pulseIn, measurementIn, limits.longSleepMs, limits.sleepFloorMs);
}

std::vector<LogLine> WakeLogic::drainLog() {
  std::vector<LogLine> out;
  out.swap(logLines);
  return out;
}

void WakeLogic::log(uint8_t level, const std::string& text) {
  logLines.push_back({level, text});
}
