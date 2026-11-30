// Host tests for the pure wake-cycle core: DutyLedger, cooldowns, WakePlanning, ReportQueue, the marker codec
// and scripted WakeLogic sequences (wakes, write results and reboots). A reboot is a new WakeLogic that keeps
// only the marker stored on the simulated SPIFFS.

#include "DutyLedger.h"
#include "Marker.h"
#include "ReportQueue.h"
#include "WakeLogic.h"
#include "WakePlanning.h"

#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

static int checks = 0, failures = 0;
#define CHECK(cond)                                                       \
  do {                                                                    \
    ++checks;                                                             \
    if (!(cond)) {                                                        \
      ++failures;                                                         \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
    }                                                                     \
  } while (0)

static const uint32_t kMinute = 60000;
static const Limits kLimits{50, 300, 50000, 30 * kMinute, 10 * kMinute, 2000, 10 * kMinute, 1000};

static ZoneView zone(const std::string& key, uint32_t mask, uint16_t seconds, bool due = true) {
  ZoneView z;
  z.key = key;
  z.name = "zone-" + key;
  z.loaded = true;
  z.active = true;
  z.outputMask = mask;
  z.dueThisHour = due;
  z.scheduledSeconds = seconds;
  return z;
}

static const Finished* findFinished(const std::vector<Finished>& list, const std::string& key) {
  for (const Finished& f : list) {
    if (f.key == key) return &f;
  }
  return nullptr;
}

static bool logContains(const std::vector<LogLine>& lines, const std::string& text) {
  for (const LogLine& line : lines) {
    if (line.text.find(text) != std::string::npos) return true;
  }
  return false;
}

static std::string encoded(const Marker& marker) {
  DynamicJsonDocument doc(256);
  encodeMarker(marker, doc);
  std::string out;
  serializeJson(doc, out);
  return out;
}

static BootRead decoded(const std::string& json, Marker& marker) {
  DynamicJsonDocument doc(512);
  if (!json.empty() && deserializeJson(doc, json)) return decodeMarker(DynamicJsonDocument(16), marker);
  return decodeMarker(doc, marker);
}

static Marker sched(uint8_t hour, uint8_t day, bool open) {
  Marker m;
  m.hasSched = true;
  m.schedHour = hour;
  m.schedDay = day;
  m.open = open;
  return m;
}

//----------------------------------------------------------------------------------------------------------------------
// Simulated device: plays the IO shell of plan 6.9 against a simulated clock, SPIFFS and Node-RED.
//----------------------------------------------------------------------------------------------------------------------

struct PulseRecord {
  Pulse pulse;
  uint32_t start, end, bootAt;
};

struct Device {
  uint32_t now;
  uint32_t bootAt = 0;
  std::string disk;               // running.Json content; "" = file missing
  std::set<int> failingWrites;    // 1-based write numbers that fail
  bool writesFail = false;        // every write fails (the shell retries within a wake, as plan 6.9 does)
  int writes = 0;
  std::unique_ptr<WakeLogic> logic;
  BootReport bootReport = BootReport::Normal;

  Clock clock{true, 8, 30};
  bool master = true, irrigation = true, datalogging = false, configReadable = true;
  std::vector<ZoneView> zones;
  std::map<std::string, uint16_t> requests;   // manual requests waiting on the server
  bool postFails = false;                     // the server never confirms a claim

  std::vector<PulseRecord> pulses;
  std::vector<Finished> finished;
  std::vector<Report> sent;
  std::vector<LogLine> logs;
  ReportQueue queue{32};
  SleepPlan lastSleep{0};

  explicit Device(uint32_t start = 1000) : now(start) { boot(); }

  void boot() {
    bootAt = now;
    logic.reset(new WakeLogic(kLimits, now));
    Marker marker;
    const BootRead read = decoded(disk.empty() ? "{}" : disk, marker);
    bootReport = logic->onBoot(read, marker);
  }

  Marker stored() const {
    Marker marker;
    decoded(disk, marker);
    return marker;
  }

  WakeInputs inputs() const {
    return WakeInputs{now, clock, master, irrigation, datalogging, configReadable, configReadable ? zones
                                                                                                  : std::vector<ZoneView>{}};
  }

  void store() {
    if (!logic->markerDirty()) return;
    const Marker marker = logic->desiredMarker();
    ++writes;
    const bool ok = !writesFail && !failingWrites.count(writes);
    if (ok) disk = encoded(marker);
    logic->markerStored(marker, ok);
  }

  HourResult wake() {
    const WakeInputs in = inputs();
    const HourResult result = logic->applyWake(in);
    store();

    const std::vector<std::string> keys = logic->claimableZones(in);
    bool claimable = false;
    for (const std::string& key : keys) claimable = claimable || requests.count(key);
    logic->wantsOpenForClaim(in, claimable);
    store();
    if (claimable && logic->claimsAllowed() && !postFails) {
      for (const std::string& key : keys) {
        auto request = requests.find(key);
        if (request == requests.end()) continue;
        logic->manualClaimed(in, key, request->second);
        requests.erase(request);
      }
    }

    if (logic->measurementDue(in)) logic->measured(now);

    while (auto pulse = logic->nextPulse(in, now)) {
      const uint32_t start = now;
      now += pulse->seconds * 1000UL;
      pulses.push_back({*pulse, start, now, bootAt});
      logic->pulseDone(*pulse, now);
    }
    for (const Finished& f : logic->finishPass()) {
      finished.push_back(f);
      queue.push({f.name, f.delivered_s, 1764500000});
    }
    store();
    queue.flush([this](const Report& r) { sent.push_back(r); return true; });
    lastSleep = logic->sleepPlan(in, now);
    for (LogLine& line : logic->drainLog()) logs.push_back(line);
    return result;
  }

  void sleep() { now += lastSleep.sleep_ms; }

  // Wakes until no zone owes water and the marker is stored, then stays awake (no final sleep).
  void runCycle() {
    for (int i = 0; i < 100; ++i) {
      wake();
      if (logic->duty().idle() && !logic->markerDirty()) return;
      sleep();
    }
    CHECK(!"cycle did not finish");
  }

  unsigned delivered(const std::string& key) const {
    unsigned total = 0;
    for (const PulseRecord& r : pulses) {
      if (r.pulse.key == key) total += r.pulse.seconds;
    }
    return total;
  }
};

// I3: every pulse waits a full cooldown after boot and after any earlier pulse on a shared output.
static void checkCooldowns(const Device& d) {
  for (size_t j = 0; j < d.pulses.size(); ++j) {
    const PulseRecord& next = d.pulses[j];
    CHECK(next.start - next.bootAt >= kLimits.cooldownMs);
    for (size_t i = 0; i < j; ++i) {
      if (d.pulses[i].pulse.outputMask & next.pulse.outputMask) {
        CHECK(next.start - d.pulses[i].end >= kLimits.cooldownMs);
      }
    }
    CHECK(next.pulse.seconds <= kLimits.maxPulseSeconds);
  }
}

//----------------------------------------------------------------------------------------------------------------------
// DutyLedger
//----------------------------------------------------------------------------------------------------------------------

static void testLedgerRules() {
  DutyLedger ledger(300, 50);
  const ZoneView a = zone("a", 1, 0);

  CHECK(ledger.scheduleRun(a, 100, 0) == 0);
  CHECK(ledger.scheduleRun(a, 60, 0) == 0);      // max rule, never stacks
  CHECK(ledger.find("a")->scheduled_s == 100);
  CHECK(ledger.scheduleRun(a, 150, 0) == 0);
  CHECK(ledger.find("a")->scheduled_s == 150);

  CHECK(!ledger.manualBusy("a"));
  CHECK(ledger.addManual(a, 100, 0) == 0);       // manual adds
  CHECK(ledger.manualBusy("a"));
  CHECK(ledger.find("a")->total() == 250);
  CHECK(ledger.addManual(a, 100, 0) == 50);      // capped at 300, 50 dropped
  CHECK(ledger.find("a")->manual_s == 150);
  CHECK(ledger.scheduleRun(a, 200, 0) == 50);    // headroom 150 left for the scheduled part
  CHECK(ledger.find("a")->scheduled_s == 150);
  CHECK(ledger.find("a")->total() == 300);

  CHECK(ledger.nextPulseSeconds("a") == 50);
  ledger.recordPulse("a", 50, 0);                // manual part first
  CHECK(ledger.find("a")->manual_s == 100 && ledger.find("a")->scheduled_s == 150);
  ledger.recordPulse("a", 50, 0);
  ledger.recordPulse("a", 50, 0);
  CHECK(!ledger.manualBusy("a") && ledger.find("a")->scheduled_s == 150);
  for (int i = 0; i < 3; ++i) ledger.recordPulse("a", 50, 0);
  CHECK(ledger.idle());
  std::vector<Finished> done = ledger.drainFinished();
  CHECK(done.size() == 1 && done[0].delivered_s == 300 && done[0].reason == CancelReason::None);
  CHECK(ledger.drainFinished().empty());

  // A short last pulse and a pulse longer than the remainder.
  ledger.scheduleRun(a, 70, 0);
  CHECK(ledger.nextPulseSeconds("a") == 50);
  ledger.recordPulse("a", 50, 0);
  CHECK(ledger.nextPulseSeconds("a") == 20);
  ledger.recordPulse("a", 50, 0);
  done = ledger.drainFinished();
  CHECK(done.size() == 1 && done[0].delivered_s == 70);

  // New scheduled run above the cap.
  CHECK(ledger.scheduleRun(zone("c", 1, 0), 400, 0) == 100);
  CHECK(ledger.find("c")->total() == 300);
  ledger.cancelAll(CancelReason::SwitchOff);
  ledger.drainFinished();

  // 0 s: entered and finished at once, so it still gets a 0 s report.
  CHECK(ledger.scheduleRun(zone("z", 1, 0), 0, 0) == 0);
  CHECK(ledger.idle());
  done = ledger.drainFinished();
  CHECK(done.size() == 1 && done[0].key == "z" && done[0].delivered_s == 0 && done[0].reason == CancelReason::None);

  // Partial report.
  ledger.scheduleRun(a, 120, 0);
  ledger.recordPulse("a", 50, 0);
  ledger.cancelAll(CancelReason::SwitchOff);
  done = ledger.drainFinished();
  CHECK(done.size() == 1 && done[0].delivered_s == 50 && done[0].undelivered_s == 70 &&
        done[0].reason == CancelReason::SwitchOff && done[0].name == "zone-a");
}

static void testLedgerReconcile() {
  DutyLedger ledger(300, 50);
  for (const char* key : {"del", "inact", "pins", "invalid", "both", "pw", "same"}) {
    ledger.scheduleRun(zone(key, 0b11, 0), 100, 0);
  }
  std::vector<ZoneView> zones;
  ZoneView inactive = zone("inact", 0b11, 0);
  inactive.active = false;
  ZoneView pins = zone("pins", 0b101, 0);
  ZoneView invalid = zone("invalid", 0, 0);
  invalid.loaded = false;
  ZoneView both = zone("both", 0, 0);         // not loaded and inactive: invalid wins
  both.loaded = false;
  both.active = false;
  ZoneView pw = zone("pw", 0b11, 250);        // pw/wm/wt changed: keep
  pw.dueThisHour = false;
  zones = {inactive, pins, invalid, both, pw, zone("same", 0b11, 0), zone("new", 0b1000, 60)};

  ledger.reconcile(zones);
  const std::vector<Finished> done = ledger.drainFinished();
  CHECK(done.size() == 5);
  CHECK(findFinished(done, "del") && findFinished(done, "del")->reason == CancelReason::ZoneDeleted);
  CHECK(findFinished(done, "inact") && findFinished(done, "inact")->reason == CancelReason::ZoneInactive);
  CHECK(findFinished(done, "pins") && findFinished(done, "pins")->reason == CancelReason::OutputsChanged);
  CHECK(findFinished(done, "invalid") && findFinished(done, "invalid")->reason == CancelReason::ZoneInvalid);
  CHECK(findFinished(done, "both") && findFinished(done, "both")->reason == CancelReason::ZoneInvalid);
  CHECK(findFinished(done, "del")->undelivered_s == 100);
  CHECK(ledger.find("pw") && ledger.find("pw")->total() == 100);
  CHECK(ledger.find("same") && !ledger.find("new"));

  // An empty but readable zone list is a real deletion.
  ledger.reconcile({});
  CHECK(ledger.idle() && ledger.drainFinished().size() == 2);
}

static void testLedgerStall() {
  DutyLedger ledger(300, 50);
  const uint32_t limit = 30 * kMinute;
  CHECK(!ledger.stalled(10 * limit, limit));    // idle never stalls
  ledger.scheduleRun(zone("a", 1, 0), 120, 1000);
  CHECK(!ledger.stalled(1000 + limit - 1, limit));
  CHECK(ledger.stalled(1000 + limit, limit));
  ledger.recordPulse("a", 50, 1000 + limit);    // progress resets the timer
  CHECK(!ledger.stalled(1000 + 2 * limit - 1, limit));
  ledger.addManual(zone("b", 2, 0), 10, 1000 + 2 * limit - 1);   // duty added counts as progress
  CHECK(!ledger.stalled(1000 + 2 * limit, limit));
  CHECK(ledger.stalled(1000 + 3 * limit - 1, limit));
}

//----------------------------------------------------------------------------------------------------------------------
// WakePlanning, ReportQueue, Marker codec
//----------------------------------------------------------------------------------------------------------------------

static void testPlanning() {
  const uint32_t anchor = 5000, interval = 10 * kMinute, tolerance = 2000;
  CHECK(!measurementDue(anchor + interval - tolerance - 1, anchor, interval, tolerance, true, true));
  CHECK(measurementDue(anchor + interval - tolerance, anchor, interval, tolerance, true, true));
  CHECK(measurementDue(anchor + interval + 5000, anchor, interval, tolerance, true, true));
  CHECK(!measurementDue(anchor + interval, anchor, interval, tolerance, false, true));
  CHECK(!measurementDue(anchor + interval, anchor, interval, tolerance, true, false));
  CHECK(measurementDue(anchor, anchor, 1000, 2000, true, true));   // tolerance above interval

  const uint32_t longSleep = 10 * kMinute, floor = 1000;
  CHECK(planSleep(200u, interval, longSleep, floor).sleep_ms == floor);
  CHECK(planSleep(0u, interval, longSleep, floor).sleep_ms == floor);
  CHECK(planSleep(50000u, interval, longSleep, floor).sleep_ms == 50000);
  CHECK(planSleep(5 * kMinute, 2 * kMinute, longSleep, floor).sleep_ms == 2 * kMinute);   // measurement first
  CHECK(planSleep(std::nullopt, interval, longSleep, floor).sleep_ms == longSleep);
  CHECK(planSleep(std::nullopt, 20 * kMinute, longSleep, floor).sleep_ms == longSleep);
  CHECK(planSleep(std::nullopt, 3 * kMinute, longSleep, floor).sleep_ms == 3 * kMinute);
  CHECK(planSleep(std::nullopt, 0, longSleep, floor).sleep_ms == floor);
}

static void testReportQueue() {
  ReportQueue queue(3);
  std::vector<Report> sent;
  bool online = false;
  auto send = [&](const Report& r) {
    if (!online) return false;
    sent.push_back(r);
    return true;
  };

  CHECK(queue.push({"a", 10, 1764500000}));
  CHECK(queue.push({"b", 20, 1764500060}));
  CHECK(queue.flush(send) == 0 && queue.size() == 2);   // offline: stays queued
  CHECK(queue.push({"c", 0, 0}));
  CHECK(!queue.push({"d", 40, 1764500120}));            // bound: oldest dropped
  CHECK(queue.size() == 3 && queue.front().name == "b");

  online = true;
  int budget = 2;
  auto flaky = [&](const Report& r) { return budget-- > 0 && send(r); };
  CHECK(queue.flush(flaky) == 2 && queue.size() == 1);
  CHECK(sent.size() == 2 && sent[0].name == "b" && sent[1].name == "c");
  CHECK(sent[0].epoch == 1764500060);
  CHECK(queue.flush(send) == 1 && queue.empty());
  CHECK(sent.size() == 3 && sent[2].name == "d" && sent[2].seconds == 40);

  CHECK(timestampNs(Report{"a", 1, 1764500000}) == 1764500000000000000ULL);
  CHECK(timestampNs(Report{"a", 1, 0}) == 0);
  // Reports of one wake get distinct timestamps, so InfluxDB can't merge two of them into one point.
  CHECK(timestampNs(Report{"a", 1, 1764500000, 2}) == 1764500000000000002ULL);
  CHECK(timestampNs(Report{"a", 1, 0, 2}) == 0);
  CHECK(epochOrZero(0) == 0);
  CHECK(epochOrZero(-5) == 0);
  CHECK(epochOrZero(kMinPlausibleEpoch - 1) == 0);
  CHECK(epochOrZero(kMinPlausibleEpoch) == (uint32_t)kMinPlausibleEpoch);
  CHECK(epochOrZero(1764500000) == 1764500000u);
}

static void testMarkerCodec() {
  CHECK(encoded(sched(8, 30, true)) == "{\"v\":2,\"sched\":{\"h\":8,\"d\":30},\"open\":true}");
  Marker closed;
  CHECK(encoded(closed) == "{\"v\":2,\"open\":false}");

  Marker m;
  CHECK(decoded(encoded(sched(8, 30, true)), m) == BootRead::Ok && m == sched(8, 30, true));
  CHECK(decoded(encoded(closed), m) == BootRead::Ok && m == closed && !m.hasSched);
  CHECK(decoded("{\"v\":2,\"sched\":{\"h\":23,\"d\":1},\"open\":false,\"checksum\":\"abc\"}", m) == BootRead::Ok &&
        m == sched(23, 1, false));

  CHECK(decoded("{}", m) == BootRead::Missing);
  CHECK(decoded("", m) == BootRead::Unreadable);           // null document (corrupt or checksum mismatch)
  CHECK(decoded("not json", m) == BootRead::Unreadable);
  CHECK(decoded("[1,2]", m) == BootRead::Unreadable);
  CHECK(decoded("{\"1\":{\"dty\":40,\"up\":[8,30],\"ovr\":0},\"checksum\":\"x\"}", m) == BootRead::Unreadable);  // v1
  CHECK(decoded("{\"v\":1,\"open\":false}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":\"2\",\"open\":false}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2,\"open\":1}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2,\"open\":false,\"sched\":5}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2,\"open\":false,\"sched\":{\"h\":24,\"d\":1}}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2,\"open\":false,\"sched\":{\"h\":3,\"d\":0}}", m) == BootRead::Unreadable);
  CHECK(decoded("{\"v\":2,\"open\":false,\"sched\":{\"h\":3}}", m) == BootRead::Unreadable);
  CHECK(!m.hasSched && !m.open);   // an unreadable decode leaves a default marker
}

//----------------------------------------------------------------------------------------------------------------------
// Cooldowns
//----------------------------------------------------------------------------------------------------------------------

static void testSharedPump() {
  Device d;
  d.now += kMinute;   // boot cooldown over
  d.zones = {zone("a", 0b011, 50), zone("b", 0b101, 50)};   // output 0 = shared pump
  CHECK(d.wake() == HourResult::WaitingForMarker);
  CHECK(d.pulses.size() == 1 && d.pulses[0].pulse.key == "a");   // one pulse per pass, not two
  CHECK(d.lastSleep.sleep_ms == kLimits.cooldownMs);
  d.sleep();
  d.now -= 1;          // one millisecond early: the pump is still cooling down
  d.wake();
  CHECK(d.pulses.size() == 1);
  CHECK(d.lastSleep.sleep_ms == kLimits.sleepFloorMs);
  d.now += 1;
  d.wake();
  CHECK(d.pulses.size() == 2 && d.pulses[1].pulse.key == "b");
  CHECK(d.pulses[1].start - d.pulses[0].end == kLimits.cooldownMs);
  checkCooldowns(d);

  // Long duty on both: never two pulses back to back on the pump.
  Device e;
  e.now += kMinute;
  e.zones = {zone("a", 0b011, 120), zone("b", 0b101, 100), zone("c", 0b1000, 60)};
  e.runCycle();
  CHECK(e.delivered("a") == 120 && e.delivered("b") == 100 && e.delivered("c") == 60);
  CHECK(e.pulses[0].pulse.key == "a" && e.pulses[1].pulse.key == "c");   // c has its own outputs
  checkCooldowns(e);
  CHECK(e.stored() == sched(8, 30, false));
}

static void testBootCooldown() {
  Device d;   // booted at d.now
  d.zones = {zone("a", 1, 30)};
  d.wake();
  CHECK(d.pulses.empty() && d.logic->duty().find("a"));
  CHECK(d.lastSleep.sleep_ms == kLimits.cooldownMs);
  d.sleep();
  d.wake();
  CHECK(d.pulses.size() == 1 && d.pulses[0].start - d.bootAt == kLimits.cooldownMs);
}

static void testPulseRefused() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 30)};
  WakeInputs in = d.inputs();
  d.logic->applyWake(in);
  d.store();
  auto pulse = d.logic->nextPulse(in, d.now);
  CHECK(pulse && pulse->seconds == 30);
  d.logic->pulseRefused(*pulse, d.now);
  CHECK(d.logic->duty().find("a")->total() == 30 && d.logic->duty().find("a")->delivered_s == 0);
  CHECK(!d.logic->nextPulse(in, d.now));
  CHECK(logContains(d.logic->drainLog(), "refused"));
  const uint32_t refusedAt = d.now;

  in.now_ms = refusedAt + kLimits.cooldownMs - 1;
  d.logic->applyWake(in);
  CHECK(!d.logic->nextPulse(in, in.now_ms));
  in.now_ms = refusedAt + kLimits.cooldownMs;
  d.logic->applyWake(in);
  CHECK(d.logic->nextPulse(in, in.now_ms).has_value());
}

//----------------------------------------------------------------------------------------------------------------------
// Wrap-around of millis() at 2^32
//----------------------------------------------------------------------------------------------------------------------

static void testWrapAround() {
  // Boot cooldown across the wrap.
  Device d(UINT32_MAX - 20000);
  d.zones = {zone("a", 1, 30)};
  d.wake();
  CHECK(d.pulses.empty() && d.lastSleep.sleep_ms == kLimits.cooldownMs);
  d.now = d.bootAt + kLimits.cooldownMs - 1;   // wrapped, just before the cooldown ends
  CHECK(d.now < d.bootAt);
  d.wake();
  CHECK(d.pulses.empty());
  d.now = d.bootAt + kLimits.cooldownMs;
  d.wake();
  CHECK(d.pulses.size() == 1);

  // Shared pump with pulses before and after the wrap.
  Device e(UINT32_MAX - 3 * kMinute);
  e.now += kMinute;
  e.zones = {zone("a", 0b011, 120), zone("b", 0b101, 100)};
  e.runCycle();
  CHECK(e.now < e.bootAt);                     // the cycle crossed 2^32
  CHECK(e.delivered("a") == 120 && e.delivered("b") == 100);
  checkCooldowns(e);

  // Stall across the wrap.
  DutyLedger ledger(300, 50);
  const uint32_t added = UINT32_MAX - 1000, limit = 30 * kMinute;
  ledger.scheduleRun(zone("a", 1, 0), 100, added);
  CHECK(!ledger.stalled(added + limit - 1, limit));
  CHECK(ledger.stalled(added + limit, limit));

  // Measurement across the wrap.
  const uint32_t anchor = UINT32_MAX - 100000, interval = 10 * kMinute;
  CHECK(!measurementDue(anchor + interval - 2001, anchor, interval, 2000, true, true));
  CHECK(measurementDue(anchor + interval - 2000, anchor, interval, 2000, true, true));
}

//----------------------------------------------------------------------------------------------------------------------
// Scripted WakeLogic sequences (plan section 10)
//----------------------------------------------------------------------------------------------------------------------

// A reboot after a later manual cycle in the same hour: no second scheduled watering.
static void testRebootAfterManualCycle() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b11, 60)};
  d.runCycle();
  CHECK(d.delivered("a") == 60 && d.stored() == sched(8, 30, false));

  d.now += 20 * kMinute;
  d.requests["a"] = 30;
  d.runCycle();
  CHECK(d.delivered("a") == 90 && d.requests.empty() && d.stored() == sched(8, 30, false));

  d.now += kMinute;
  d.boot();
  CHECK(d.bootReport == BootReport::Normal);
  d.now += kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  d.sleep();
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.delivered("a") == 90);
}

// An all-0 s hour, then a wm increase and a reboot: no watering, one flash write.
static void testZeroSecondHour() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 0), zone("b", 2, 0, false)};
  CHECK(d.wake() == HourResult::WaitingForMarker);
  CHECK(d.writes == 1 && d.stored() == sched(8, 30, false));
  CHECK(d.finished.size() == 1 && d.finished[0].key == "a" && d.finished[0].delivered_s == 0);
  CHECK(d.sent.size() == 1 && d.sent[0].name == "zone-a" && d.sent[0].seconds == 0);

  d.zones[0].scheduledSeconds = 60;
  d.now += 10 * kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  d.boot();
  d.now += kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.pulses.empty() && d.writes == 1);
}

// A reboot during a cycle: warning, nothing resumes, cooldown after boot.
static void testRebootDuringCycle() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b11, 120)};
  d.wake();
  CHECK(d.pulses.size() == 1 && d.stored() == sched(8, 30, true));

  d.now += 5000;      // reset during the next pulse
  d.boot();
  CHECK(d.bootReport == BootReport::Interrupted);
  CHECK(d.logic->markerDirty() && !d.logic->desiredMarker().open);
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.pulses.size() == 1 && d.logic->duty().idle() && d.stored() == sched(8, 30, false));

  // A manual request right after the reboot still waits for the boot cooldown.
  d.requests["a"] = 20;
  d.now += 1000;
  d.wake();
  CHECK(d.requests.empty() && d.pulses.size() == 1 && d.stored() == sched(8, 30, true));
  d.runCycle();
  CHECK(d.pulses.size() == 2 && d.pulses[1].pulse.seconds == 20);
  CHECK(d.pulses[1].start - d.bootAt >= kLimits.cooldownMs);
  checkCooldowns(d);
  CHECK(d.stored() == sched(8, 30, false));
}

// An unreadable marker, then a second reboot in the same hour: still blocked.
static void testUnreadableMarker() {
  Device d;
  d.disk = "{\"1\":{\"dty\":40,\"up\":[8,30]},\"checksum\":\"x\"}";   // v1
  d.boot();
  CHECK(d.bootReport == BootReport::Unreadable);
  d.now += kMinute;
  d.zones = {zone("a", 1, 60)};
  d.requests["a"] = 30;

  d.clock.valid = false;               // no clock yet: no evaluation, manual waits (I5)
  CHECK(d.wake() == HourResult::NotEvaluated);
  CHECK(d.writes == 0 && d.requests.size() == 1 && d.pulses.empty());
  d.requests.clear();

  d.clock.valid = true;
  CHECK(d.wake() == HourResult::Blocked);
  CHECK(d.pulses.empty() && d.stored() == sched(8, 30, false));
  CHECK(logContains(d.logs, "blocked"));
  d.now += 10 * kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);

  d.boot();
  CHECK(d.bootReport == BootReport::Normal);
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.pulses.empty());

  // Same with a failed block write: the reboot finds the old file and blocks again.
  Device e;
  e.disk = "{\"v\":1,\"open\":false}";
  e.boot();
  e.now += kMinute;
  e.zones = {zone("a", 1, 60)};
  e.writesFail = true;
  CHECK(e.wake() == HourResult::Blocked);
  CHECK(e.disk == "{\"v\":1,\"open\":false}" && e.logic->markerDirty() && e.pulses.empty());
  e.boot();
  CHECK(e.bootReport == BootReport::Unreadable);
  e.writesFail = false;
  CHECK(e.wake() == HourResult::Blocked);
  CHECK(e.stored() == sched(8, 30, false) && e.pulses.empty());

  // The hour either side of the block stays blocked too (a skewed first reading); the hour after that
  // is evaluated normally.
  e.clock.hour = 9;
  e.now += 10 * kMinute;
  CHECK(e.wake() == HourResult::AlreadyDone);
  e.clock.hour = 10;
  e.now += 10 * kMinute;
  e.runCycle();
  CHECK(e.delivered("a") == 60 && e.stored() == sched(10, 30, false));
}

// Switches off at :05 before evaluation, on at :20: the hour runs.
static void testSwitchOffBeforeEvaluation() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60)};
  d.irrigation = false;
  CHECK(d.wake() == HourResult::NotEvaluated);
  CHECK(d.writes == 0 && d.pulses.empty());
  d.irrigation = true;
  d.master = false;
  d.now += 5 * kMinute;
  CHECK(d.wake() == HourResult::NotEvaluated);

  d.master = true;
  d.now += 10 * kMinute;
  d.runCycle();
  CHECK(d.delivered("a") == 60 && d.stored() == sched(8, 30, false));
}

// Switches off during a cycle, on again in the same hour: the hour does not run again.
static void testSwitchOffDuringCycle() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b011, 120), zone("b", 0b100, 30)};
  d.wake();
  CHECK(d.pulses.size() == 2 && d.stored() == sched(8, 30, true));
  CHECK(d.sent.size() == 1 && d.sent[0].name == "zone-b" && d.sent[0].seconds == 30);   // b done in one pulse
  d.sleep();

  d.irrigation = false;
  d.wake();
  CHECK(d.logic->duty().idle() && d.pulses.size() == 2);
  const Finished* a = findFinished(d.finished, "a");
  CHECK(a && a->reason == CancelReason::SwitchOff && a->delivered_s == 50 && a->undelivered_s == 70);
  CHECK(d.sent.size() == 2 && d.sent[1].name == "zone-a" && d.sent[1].seconds == 50);   // partial report
  CHECK(d.stored() == sched(8, 30, false));                                              // marker closed
  CHECK(d.lastSleep.sleep_ms == kLimits.longSleepMs);

  d.irrigation = true;
  d.now += 5 * kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  d.sleep();
  d.wake();
  CHECK(d.pulses.size() == 2);
}

// An unreadable plantConfig during a cycle: nothing cancelled by reconcile, long sleep, stall after 30 min.
static void testUnreadableConfigDuringCycle() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 300)};
  d.wake();
  CHECK(d.pulses.size() == 1);
  const uint32_t progress = d.pulses[0].end;
  d.sleep();

  d.configReadable = false;
  int wakes = 0;
  while (!d.logic->duty().idle() && wakes < 20) {
    d.wake();
    ++wakes;
    if (d.now - progress < kLimits.stallMs) {
      CHECK(d.logic->duty().find("a") && d.logic->duty().find("a")->total() == 250);
      CHECK(d.lastSleep.sleep_ms == kLimits.longSleepMs);
    }
    d.sleep();
  }
  CHECK(d.pulses.size() == 1);
  const Finished* a = findFinished(d.finished, "a");
  CHECK(a && a->reason == CancelReason::Stalled && a->delivered_s == 50);
  CHECK(d.stored() == sched(8, 30, false));
  CHECK(logContains(d.logs, "stalled") && logContains(d.logs, "plantConfig unreadable"));
}

// An hour without due zones, then wt gains the current hour: no watering until the next hour.
static void testNoDueZoneThenWtChange() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60, false)};
  CHECK(d.wake() == HourResult::NoDueZone);
  CHECK(d.writes == 0);
  d.zones[0].dueThisHour = true;
  d.now += 10 * kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.pulses.empty());

  d.clock.hour = 9;
  d.now += 10 * kMinute;
  d.runCycle();
  CHECK(d.delivered("a") == 60);
}

// A failed write at every row of plan 7.2, then a successful retry.
static void testFailedWrites() {
  // Row 1: hour evaluation with due zones. The runs stay held back, nothing waters.
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60)};
  d.writesFail = true;
  CHECK(d.wake() == HourResult::WaitingForMarker);
  CHECK(d.pulses.empty() && d.logic->duty().idle() && d.disk.empty());
  CHECK(d.lastSleep.sleep_ms == kLimits.longSleepMs);   // no pulse possible
  CHECK(logContains(d.logs, "marker write failed"));
  d.writesFail = false;
  d.sleep();
  CHECK(d.wake() == HourResult::WaitingForMarker);      // retry in the same hour
  CHECK(d.stored() == sched(8, 30, true) && d.pulses.size() == 1);
  d.runCycle();
  CHECK(d.delivered("a") == 60);

  // Row 1, the hour passes before a write succeeds: the hour is skipped, never watered later.
  Device h;
  h.now += kMinute;
  h.zones = {zone("a", 1, 60)};
  h.writesFail = true;
  h.wake();
  h.sleep();
  h.wake();
  h.clock.hour = 9;
  h.zones[0].dueThisHour = false;
  h.sleep();
  CHECK(h.wake() == HourResult::NoDueZone);
  CHECK(!h.logic->markerDirty() && h.pulses.empty() && h.disk.empty());
  CHECK(logContains(h.logs, "dropped before start"));

  // Row 1, switched off while held back: the hour stays open and runs once switched on.
  Device s;
  s.now += kMinute;
  s.zones = {zone("a", 1, 60)};
  s.writesFail = true;
  s.wake();
  s.irrigation = false;
  s.sleep();
  s.wake();
  CHECK(!s.logic->markerDirty() && s.disk.empty());
  s.writesFail = false;
  s.irrigation = true;
  s.sleep();
  CHECK(s.wake() == HourResult::WaitingForMarker);
  s.runCycle();
  CHECK(s.delivered("a") == 60);

  // Row 2 (unreadable marker block) is covered in testUnreadableMarker.

  // Row 3: open:true for a claimable manual request. No claim, the request stays on the server.
  Device m;
  m.now += kMinute;
  m.zones = {zone("a", 1, 60, false)};
  m.requests["a"] = 30;
  m.writesFail = true;
  m.wake();
  CHECK(m.requests.size() == 1 && m.logic->duty().idle() && m.disk.empty());
  CHECK(m.logic->markerDirty());        // the open request stays pending; the write is retried next wake
  m.writesFail = false;
  m.sleep();
  m.runCycle();
  CHECK(m.requests.empty() && m.delivered("a") == 30 && m.stored() == Marker());

  // Row 4: closing when the ledger becomes idle. The RAM state is closed; a reboot gives a false warning.
  Device c;
  c.now += kMinute;
  c.zones = {zone("a", 1, 50)};
  c.failingWrites = {2};
  c.wake();
  CHECK(c.delivered("a") == 50 && c.logic->duty().idle());
  CHECK(c.stored() == sched(8, 30, true) && c.logic->markerDirty());
  c.sleep();
  c.wake();
  CHECK(c.stored() == sched(8, 30, false) && c.pulses.size() == 1);

  Device r;
  r.now += kMinute;
  r.zones = {zone("a", 1, 50)};
  r.failingWrites = {2};
  r.wake();
  r.boot();                              // reboot before the retry
  CHECK(r.bootReport == BootReport::Interrupted);
  // Row 5: closing after boot found open:true, failing for a whole wake.
  r.writesFail = true;
  CHECK(r.wake() == HourResult::AlreadyDone);
  CHECK(r.stored() == sched(8, 30, true) && r.logic->markerDirty());
  r.writesFail = false;
  r.sleep();
  r.wake();
  CHECK(r.stored() == sched(8, 30, false) && r.pulses.size() == 1);
}

// A manual request while the zone's manual part is busy is not claimable; it waits on the server.
static void testManualBusy() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60, false)};
  d.requests["a"] = 120;
  d.wake();
  CHECK(d.requests.empty() && d.pulses.size() == 1 && d.logic->duty().manualBusy("a"));
  d.requests["a"] = 30;
  CHECK(d.logic->claimableZones(d.inputs()).empty());
  d.sleep();
  d.wake();                               // 70 s manual left before the pass
  CHECK(d.requests.size() == 1 && d.pulses.size() == 2);
  d.sleep();
  d.wake();                               // 20 s manual left before the pass, done after it
  CHECK(d.requests.size() == 1 && d.pulses.size() == 3 && d.logic->duty().idle());
  d.sleep();
  d.wake();                               // claimable again
  CHECK(d.requests.empty() && d.pulses.size() == 4 && d.pulses[3].pulse.seconds == 30);

  // Manual and scheduled: total capped at 300, manual part first.
  Device e;
  e.now += kMinute;
  e.zones = {zone("a", 1, 280)};
  e.requests["a"] = 100;
  e.wake();
  CHECK(e.pulses.size() == 1);
  // 280 scheduled + 20 manual (80 dropped); the first pulse takes the 20 manual seconds first.
  CHECK(e.delivered("a") == 50 && e.logic->duty().find("a")->manual_s == 0 &&
        e.logic->duty().find("a")->scheduled_s == 250);
  CHECK(logContains(e.logs, "80s dropped by the 300s cap"));
}

// open:true is desired only when a request is claimable.
static void testOpenOnlyWhenClaimable() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60, false)};
  d.wake();
  CHECK(d.writes == 0);

  WakeInputs in = d.inputs();
  d.logic->applyWake(in);
  CHECK(!d.logic->wantsOpenForClaim(in, false) && !d.logic->markerDirty());
  in.irrigation = false;
  CHECK(!d.logic->wantsOpenForClaim(in, true) && !d.logic->markerDirty());
  in.irrigation = true;
  in.configReadable = false;
  CHECK(!d.logic->wantsOpenForClaim(in, true) && !d.logic->markerDirty());
  in.configReadable = true;
  in.zones[0].active = false;
  CHECK(d.logic->claimableZones(in).empty());
  CHECK(!d.logic->wantsOpenForClaim(in, true) && !d.logic->markerDirty());
  in.zones[0].active = true;
  CHECK(d.logic->wantsOpenForClaim(in, true) && d.logic->markerDirty() && d.logic->desiredMarker().open);

  // A claim before the open marker is confirmed is refused and adds nothing.
  CHECK(!d.logic->claimsAllowed());
  CHECK(d.logic->manualClaimed(in, "a", 30) == 30 && d.logic->duty().idle());
  // The open request outlives the pass, so a server that never confirms costs no extra writes.
  d.logic->finishPass();
  CHECK(d.logic->markerDirty());
  // It ends once no request is claimable any more.
  CHECK(!d.logic->wantsOpenForClaim(in, false) && !d.logic->markerDirty());
}

// A cycle across an hour boundary: duty continues with a warning, the new hour uses the max rule.
static void testHourBoundary() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 300)};
  d.wake();
  CHECK(d.delivered("a") == 50);
  d.clock.hour = 9;
  d.zones[0].scheduledSeconds = 60;
  d.sleep();
  CHECK(d.wake() == HourResult::WaitingForMarker);
  CHECK(logContains(d.logs, "continues into h=9") && logContains(d.logs, "keeping the larger"));
  CHECK(d.stored() == sched(9, 30, true));
  d.runCycle();
  CHECK(d.delivered("a") == 300);       // 250 left beat the new 60
  checkCooldowns(d);
}

// Zone config changes during a cycle (D4) through the whole core.
static void testConfigChangeDuringCycle() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b01, 120), zone("b", 0b10, 120)};
  d.wake();
  CHECK(d.pulses.size() == 2);
  d.zones[0].outputMask = 0b100;        // a: outputs changed -> cancelled
  d.zones[1].scheduledSeconds = 10;     // b: pw changed -> keeps its duty
  d.sleep();
  d.runCycle();
  const Finished* a = findFinished(d.finished, "a");
  CHECK(a && a->reason == CancelReason::OutputsChanged && a->delivered_s == 50);
  CHECK(d.delivered("a") == 50 && d.delivered("b") == 120);
}

// Runs held back by a failed marker write are rebuilt from the current zones on the retry, so a config
// change in between is never committed with stale outputs or a stale active flag (D4).
static void testHeldRunUsesCurrentZones() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b01, 60), zone("b", 0b10, 60)};
  d.writesFail = true;
  CHECK(d.wake() == HourResult::WaitingForMarker);
  d.writesFail = false;
  d.zones[0].outputMask = 0b100;          // a: outputs changed while held back
  d.zones[1].active = false;              // b: switched inactive while held back
  d.sleep();
  CHECK(d.wake() == HourResult::WaitingForMarker);
  CHECK(d.pulses.size() == 1 && d.pulses[0].pulse.key == "a" && d.pulses[0].pulse.outputMask == 0b100);
  d.runCycle();
  CHECK(d.delivered("a") == 60 && d.delivered("b") == 0);
  checkCooldowns(d);
}

// A clock that steps back an hour (an RTC read fails near the boundary and the system clock is behind)
// must not water an hour twice (I6). The marker only holds the last hour, so a RAM history covers it.
static void testClockStepsBack() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b01, 60), zone("b", 0b10, 60, false)};
  d.runCycle();                               // 08:00, zone a
  d.clock.hour = 9;
  d.zones[0].dueThisHour = false;
  d.zones[1].dueThisHour = true;
  d.now += 10 * kMinute;
  d.runCycle();                               // 09:00, zone b
  CHECK(d.delivered("a") == 60 && d.delivered("b") == 60);

  d.clock.hour = 8;                           // the clock steps back
  d.zones[0].dueThisHour = true;
  d.zones[1].dueThisHour = false;
  d.now += 10 * kMinute;
  CHECK(d.wake() == HourResult::AlreadyDone);
  d.clock.hour = 9;                           // and forward again
  d.zones[0].dueThisHour = false;
  d.zones[1].dueThisHour = true;
  d.sleep();
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.delivered("a") == 60 && d.delivered("b") == 60);

  // A reboot after hour 8 ran, then hour 9, then a step back to 8: the hour stored at boot is remembered.
  Device r;
  r.now += kMinute;
  r.zones = {zone("a", 0b01, 60), zone("b", 0b10, 60, false)};
  r.runCycle();                               // 08:00, zone a
  r.now += kMinute;
  r.boot();
  r.clock.hour = 9;
  r.zones[0].dueThisHour = false;
  r.zones[1].dueThisHour = true;
  r.now += 10 * kMinute;
  r.runCycle();                               // 09:00, zone b
  r.clock.hour = 8;                           // the clock steps back
  r.zones[0].dueThisHour = true;
  r.zones[1].dueThisHour = false;
  r.now += 10 * kMinute;
  CHECK(r.wake() == HourResult::AlreadyDone);
  CHECK(r.delivered("a") == 60 && r.delivered("b") == 60);
}

// A reading that falls due during a pulse is taken late, but the grid stays where it was (G1).
static void testMeasurementGrid() {
  WakeLogic logic(kLimits, 0);
  WakeInputs in{};
  in.master = in.irrigation = in.datalogging = in.configReadable = true;
  const uint32_t start = 1000, interval = kLimits.measureIntervalMs;

  in.now_ms = start;
  CHECK(logic.measurementDue(in));
  logic.measured(start);

  in.now_ms = start + interval + 40000;       // 40 s late, behind a pulse
  CHECK(logic.measurementDue(in));
  logic.measured(in.now_ms);
  CHECK(logic.sleepPlan(in, in.now_ms).sleep_ms == interval - 40000);   // back on the grid
  in.now_ms = start + 2 * interval - 3000;
  CHECK(!logic.measurementDue(in));
  in.now_ms = start + 2 * interval - 2000;    // within the tolerance
  CHECK(logic.measurementDue(in));

  // After a long gap (datalogging was off) the grid restarts at the wake.
  in.now_ms = start + 9 * interval + 12345;
  logic.measured(in.now_ms);
  CHECK(logic.sleepPlan(in, in.now_ms).sleep_ms == interval);

  // A reading taken slightly early (inside the tolerance) must not move the anchor into the future,
  // or the device would sleep 1 s and measure a second time.
  const uint32_t anchor = in.now_ms;
  in.now_ms = anchor + interval - 1000;
  CHECK(logic.measurementDue(in));
  logic.measured(in.now_ms);
  CHECK(logic.sleepPlan(in, in.now_ms).sleep_ms == interval);
  in.now_ms += 500;                           // a short wake later, still before the old grid point
  CHECK(!logic.measurementDue(in));
}

// Zones sharing a pump take turns instead of one finishing before the other starts, also with an
// independent zone in between.
static void testSharedPumpTakesTurns() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 0b0011, 150), zone("b", 0b0101, 150), zone("c", 0b1000, 100)};
  d.runCycle();
  std::string pump;
  for (const PulseRecord& p : d.pulses) {
    if (p.pulse.key != "c") pump += p.pulse.key;
  }
  CHECK(pump == "ababab");
  CHECK(d.delivered("a") == 150 && d.delivered("b") == 150 && d.delivered("c") == 100);
  checkCooldowns(d);
}

// Hour h ran, then the marker got corrupted, and the first valid clock after the reboot read h-1
// (a failed RTC read). Blocking only h-1 would let h water again, so the hours either side are blocked too.
static void testUnreadableMarkerSkewedClock() {
  Device d;
  d.now += kMinute;
  d.clock.hour = 23;
  d.zones = {zone("a", 0b01, 60)};
  d.runCycle();
  CHECK(d.delivered("a") == 60);
  d.disk = "{\"v\":2,\"sched\":{\"h\":99,\"d\":30},\"open\":false}";   // corrupt
  d.now += kMinute;
  d.boot();
  CHECK(d.bootReport == BootReport::Unreadable);
  d.clock.hour = 22;                          // skewed first reading
  d.zones[0].dueThisHour = false;
  d.now += kMinute;
  CHECK(d.wake() == HourResult::Blocked);
  d.clock.hour = 23;                          // the real hour again
  d.zones[0].dueThisHour = true;
  d.sleep();
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.delivered("a") == 60);
}

// The clock gives only the day of the month, so across a month end the neighbour hour's day is unknown.
// Every day it could be is blocked.
static void testUnreadableMarkerMonthEnd() {
  const char* corrupt = "{\"v\":2,\"sched\":{\"h\":99,\"d\":30},\"open\":false}";

  // Hour 0 of the 1st ran; the first reading after the reboot is an hour behind (23:xx on the 31st).
  Device d;
  d.now += kMinute;
  d.clock = Clock{true, 0, 1};
  d.zones = {zone("a", 0b01, 60)};
  d.runCycle();
  d.disk = corrupt;
  d.now += kMinute;
  d.boot();
  d.clock = Clock{true, 23, 31};
  d.zones[0].dueThisHour = false;
  d.now += kMinute;
  CHECK(d.wake() == HourResult::Blocked);
  d.clock = Clock{true, 0, 1};
  d.zones[0].dueThisHour = true;
  d.sleep();
  CHECK(d.wake() == HourResult::AlreadyDone);
  CHECK(d.delivered("a") == 60);

  // Hour 23 of the 30th (a 30-day month) ran; the first reading is an hour ahead (00:xx on the 1st).
  Device e;
  e.now += kMinute;
  e.clock = Clock{true, 23, 30};
  e.zones = {zone("a", 0b01, 60)};
  e.runCycle();
  e.disk = corrupt;
  e.now += kMinute;
  e.boot();
  e.clock = Clock{true, 0, 1};
  e.zones[0].dueThisHour = false;
  e.now += kMinute;
  CHECK(e.wake() == HourResult::Blocked);
  e.clock = Clock{true, 23, 30};
  e.zones[0].dueThisHour = true;
  e.sleep();
  CHECK(e.wake() == HourResult::AlreadyDone);
  CHECK(e.delivered("a") == 60);
}

// A claim the server never confirms keeps the marker open, instead of writing open and closed on
// every wake (about 100,000 flash writes a year while the server misbehaves).
static void testFailedClaimDoesNotWearFlash() {
  Device d;
  d.now += kMinute;
  d.zones = {zone("a", 1, 60, false)};
  d.requests["a"] = 30;
  d.postFails = true;
  d.wake();
  CHECK(d.writes == 1 && d.stored().open && d.logic->duty().idle());
  for (int i = 0; i < 5; ++i) {
    d.sleep();
    d.wake();
  }
  CHECK(d.writes == 1 && d.requests.size() == 1);

  d.postFails = false;                        // the server confirms again
  d.sleep();
  d.runCycle();
  CHECK(d.requests.empty() && d.delivered("a") == 30 && !d.stored().open);

  // A request that disappears from the server (cancelled) closes the marker at the next wake.
  Device c;
  c.now += kMinute;
  c.zones = {zone("a", 1, 60, false)};
  c.requests["a"] = 30;
  c.postFails = true;
  c.wake();
  CHECK(c.stored().open);
  c.requests.clear();
  c.sleep();
  c.wake();
  CHECK(!c.stored().open && c.writes == 2);
}

int main() {
  testLedgerRules();
  testLedgerReconcile();
  testLedgerStall();
  testPlanning();
  testReportQueue();
  testMarkerCodec();
  testSharedPump();
  testBootCooldown();
  testPulseRefused();
  testWrapAround();
  testRebootAfterManualCycle();
  testZeroSecondHour();
  testRebootDuringCycle();
  testUnreadableMarker();
  testSwitchOffBeforeEvaluation();
  testSwitchOffDuringCycle();
  testUnreadableConfigDuringCycle();
  testNoDueZoneThenWtChange();
  testFailedWrites();
  testManualBusy();
  testOpenOnlyWhenClaimable();
  testHourBoundary();
  testConfigChangeDuringCycle();
  testHeldRunUsesCurrentZones();
  testClockStepsBack();
  testMeasurementGrid();
  testSharedPumpTakesTurns();
  testUnreadableMarkerSkewedClock();
  testUnreadableMarkerMonthEnd();
  testFailedClaimDoesNotWearFlash();

  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
