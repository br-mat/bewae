////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// WakeLogic: every watering decision of one wake, as a pure core. It receives inputs (clock, switches, zones, write
// and pulse results) and answers what to do. It never touches hardware, the network or SPIFFS, so the whole wake and
// reboot logic runs in the host tests. See refactor/wake-cycle-plan.md, section 6.3.
//
// Time rule: millis() values are stored, but only elapsed times are compared (now - then, unsigned).
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "Board.h"
#include "DutyLedger.h"
#include "Marker.h"
#include "WakePlanning.h"

// Passed in by the shell from config.h, so the core does not depend on it.
struct Limits {
  uint16_t maxPulseSeconds;     // max_active_time_sec
  uint16_t maxTotalSeconds;     // max_total_water_time_sec
  uint32_t cooldownMs;          // max(SOLENOID_COOLDOWN, DRIVER_COOLDOWN)
  uint32_t stallMs;             // duty owed without progress this long cancels the cycle
  uint32_t measureIntervalMs;   // measure_intervall
  uint32_t measureToleranceMs;
  uint32_t longSleepMs;
  uint32_t sleepFloorMs;
};

struct Clock {
  bool valid;
  uint8_t hour, day;
};

struct WakeInputs {
  uint32_t now_ms;
  Clock clock;
  bool master, irrigation, datalogging;
  bool configReadable;            // plantConfig parsed and within max_groups
  std::vector<ZoneView> zones;    // in config order; passes walk them in this order
};

struct Pulse {
  std::string key, name;
  uint32_t outputMask;
  uint16_t seconds;
};

struct LogLine {
  uint8_t level;                  // LogFire levels: 0 debug, 1 info, 2 warning, 3 error
  std::string text;
};

// What onBoot() found, for the shell's boot log line (it adds the reset reason). Interrupted means the
// marker was open: a cycle was running, or a manual request was being claimed and nothing ran yet.
enum class BootReport : uint8_t { Normal, Interrupted, Unreadable };

enum class HourResult : uint8_t {
  NotEvaluated,      // switches off, clock invalid or config unreadable: the hour stays open
  AlreadyDone,       // sched, or the RAM history of evaluated hours, has this hour
  NoDueZone,         // RAM flag only
  WaitingForMarker,  // due zones held back until markerStored() confirms {sched: this hour}
  Blocked,           // first valid-clock wake after an unreadable marker: this hour never waters
};

class WakeLogic {
 public:
  WakeLogic(const Limits& limits, uint32_t boot_ms);   // every output starts its cooldown at boot
  BootReport onBoot(BootRead read, const Marker& stored);

  // Step 3a-e: switches, stall check, reconcile, hour evaluation.
  HourResult applyWake(const WakeInputs& in);

  // Marker: the shell stores desiredMarker() whenever markerDirty() and reports the result.
  Marker desiredMarker() const;
  bool markerDirty() const { return desiredMarker() != confirmed; }
  void markerStored(const Marker& written, bool ok);

  // Step 3f. claimableZones() is independent of the marker; claims may only be posted once claimsAllowed().
  std::vector<std::string> claimableZones(const WakeInputs& in) const;
  bool wantsOpenForClaim(const WakeInputs& in, bool requestClaimable);   // sets desired open:true
  bool claimsAllowed() const { return confirmed.open; }
  uint16_t manualClaimed(const WakeInputs& in, const std::string& key, uint16_t seconds);  // returns dropped s

  // Step 5. Call nextPulse() until it returns nothing; report every pulse it returned.
  std::optional<Pulse> nextPulse(const WakeInputs& in, uint32_t now_ms);
  void pulseDone(const Pulse& pulse, uint32_t end_ms);
  void pulseRefused(const Pulse& pulse, uint32_t now_ms);   // live guard fired: restart cooldown, no water
  std::vector<Finished> finishPass();                       // end of step 5: reports; closes the marker if idle

  bool measurementDue(const WakeInputs& in) const;
  void measured(uint32_t start_ms);
  SleepPlan sleepPlan(const WakeInputs& in, uint32_t now_ms) const;

  std::vector<LogLine> drainLog();
  const DutyLedger& duty() const { return ledger; }

 private:
  struct Hour {
    uint8_t hour, day;
    bool operator==(const Hour& o) const { return hour == o.hour && day == o.day; }
    bool operator!=(const Hour& o) const { return !(*this == o); }
  };
  struct HeldRun {
    ZoneView zone;
    uint16_t seconds;
  };

  static bool switchesOn(const WakeInputs& in) { return in.master && in.irrigation; }
  void blockAround(const Hour& now);   // the hour and its neighbours, after an unreadable marker
  void rememberHour(const Hour& hour);
  bool hourEvaluated(const Hour& hour) const;
  bool pulsePossible(const WakeInputs& in) const;
  uint32_t cooldownLeft(uint32_t mask, uint32_t now_ms) const;
  void stamp(uint32_t mask, uint32_t when_ms);
  void dropHeld(const char* why);
  bool heldHasDuty() const;
  void log(uint8_t level, const std::string& text);

  Limits limits;
  DutyLedger ledger;
  std::array<uint32_t, Board::maxOutputChannels> lastPulseEnd{};
  Marker confirmed;           // last marker known to be on SPIFFS
  Marker desiredSched;        // sched part of the desired marker; open is derived
  bool markerUnreadable = false;
  // Every hour evaluated since boot (due zones, none, or blocked). The marker only holds the last one,
  // so this keeps a clock that steps back from evaluating an hour again (I6).
  static constexpr size_t kRecentHours = 24;
  std::array<Hour, kRecentHours> recentHours{};
  size_t recentCount = 0, recentNext = 0;
  std::optional<Hour> lastClockHour;
  std::vector<HeldRun> held;
  Hour heldHour{0, 0};
  bool claimOpen = false;
  bool measuredOnce = false;
  uint32_t measureAnchor = 0;
  std::vector<std::string> pulsedThisPass;   // each zone pulses at most once per pass
  uint32_t wake_ms = 0;
  std::vector<LogLine> logLines;
};
