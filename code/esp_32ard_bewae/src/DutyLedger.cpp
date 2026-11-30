#include "DutyLedger.h"

#include <algorithm>

const char* cancelReasonName(CancelReason reason) {
  switch (reason) {
    case CancelReason::None: return "done";
    case CancelReason::ZoneDeleted: return "zone deleted";
    case CancelReason::ZoneInactive: return "zone inactive";
    case CancelReason::OutputsChanged: return "outputs changed";
    case CancelReason::ZoneInvalid: return "zone invalid";
    case CancelReason::SwitchOff: return "switch off";
    case CancelReason::Stalled: return "stalled";
  }
  return "?";
}

DutyLedger::DutyLedger(uint16_t maxTotalSeconds, uint16_t maxPulseSeconds)
    : maxTotal(maxTotalSeconds), maxPulse(maxPulseSeconds) {}

ZoneDuty& DutyLedger::entry(const ZoneView& zone) {
  for (ZoneDuty& duty : duties) {
    if (duty.key == zone.key) return duty;
  }
  ZoneDuty duty;
  duty.key = zone.key;
  duty.name = zone.name;
  duty.outputMask = zone.outputMask;
  duties.push_back(duty);
  return duties.back();
}

uint16_t DutyLedger::scheduleRun(const ZoneView& zone, uint16_t seconds, uint32_t now_ms) {
  ZoneDuty& duty = entry(zone);
  const uint16_t wanted = std::max(duty.scheduled_s, seconds);
  const uint16_t headroom = maxTotal - std::min(duty.manual_s, maxTotal);
  duty.scheduled_s = std::min(wanted, headroom);
  lastProgress_ms = now_ms;
  const uint16_t dropped = wanted - duty.scheduled_s;
  finishIfDone(zone.key);
  return dropped;
}

uint16_t DutyLedger::addManual(const ZoneView& zone, uint16_t seconds, uint32_t now_ms) {
  ZoneDuty& duty = entry(zone);
  const uint16_t headroom = maxTotal - std::min<uint16_t>(duty.total(), maxTotal);
  const uint16_t added = std::min(seconds, headroom);
  duty.manual_s += added;
  lastProgress_ms = now_ms;
  finishIfDone(zone.key);
  return seconds - added;
}

const ZoneDuty* DutyLedger::find(const std::string& key) const {
  for (const ZoneDuty& duty : duties) {
    if (duty.key == key) return &duty;
  }
  return nullptr;
}

bool DutyLedger::manualBusy(const std::string& key) const {
  const ZoneDuty* duty = find(key);
  return duty && duty->manual_s > 0;
}

uint16_t DutyLedger::nextPulseSeconds(const std::string& key) const {
  const ZoneDuty* duty = find(key);
  return duty ? std::min(duty->total(), maxPulse) : 0;
}

void DutyLedger::recordPulse(const std::string& key, uint16_t seconds, uint32_t now_ms) {
  for (ZoneDuty& duty : duties) {
    if (duty.key != key) continue;
    seconds = std::min(seconds, duty.total());
    const uint16_t fromManual = std::min(seconds, duty.manual_s);
    duty.manual_s -= fromManual;
    duty.scheduled_s -= seconds - fromManual;
    duty.delivered_s += seconds;
    duty.pulsed = true;
    duty.lastPulse_ms = now_ms;
    lastProgress_ms = now_ms;
    finishIfDone(key);
    return;
  }
}

void DutyLedger::finishIfDone(const std::string& key) {
  for (size_t i = 0; i < duties.size(); ++i) {
    if (duties[i].key == key && duties[i].total() == 0) {
      cancelAt(i, CancelReason::None);
      return;
    }
  }
}

void DutyLedger::cancelAt(size_t index, CancelReason reason) {
  const ZoneDuty& duty = duties[index];
  finished.push_back({duty.key, duty.name, duty.delivered_s, duty.total(), reason});
  duties.erase(duties.begin() + index);
}

void DutyLedger::reconcile(const std::vector<ZoneView>& zones) {
  for (size_t i = 0; i < duties.size();) {
    const ZoneView* zone = nullptr;
    for (const ZoneView& candidate : zones) {
      if (candidate.key == duties[i].key) zone = &candidate;
    }
    CancelReason reason = CancelReason::None;
    if (!zone) reason = CancelReason::ZoneDeleted;
    // An unloaded zone has no trustworthy ps or pp, so check it before them.
    else if (!zone->loaded) reason = CancelReason::ZoneInvalid;
    else if (!zone->active) reason = CancelReason::ZoneInactive;
    else if (zone->outputMask != duties[i].outputMask) reason = CancelReason::OutputsChanged;

    if (reason == CancelReason::None) {
      ++i;
    } else {
      cancelAt(i, reason);
    }
  }
}

void DutyLedger::cancelAll(CancelReason reason) {
  while (!duties.empty()) cancelAt(0, reason);
}

bool DutyLedger::stalled(uint32_t now_ms, uint32_t limit_ms) const {
  return !duties.empty() && now_ms - lastProgress_ms >= limit_ms;
}

std::vector<Finished> DutyLedger::drainFinished() {
  std::vector<Finished> out;
  out.swap(finished);
  return out;
}
