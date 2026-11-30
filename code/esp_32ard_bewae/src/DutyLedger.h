////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// DutyLedger: the seconds every zone still owes in the current cycle (RAM only, lost on restart by design).
// Pure logic, no Arduino dependencies, so it runs in the host tests.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <string>
#include <vector>

// What the core needs from one plantConfig entry, filled by the shell.
struct ZoneView {
  std::string key, name;
  bool loaded = false;            // verifyScheduleConfig() passed
  bool active = false;            // ps
  uint32_t outputMask = 0;        // pp as a bit mask
  bool dueThisHour = false;       // wt has the current hour
  uint16_t scheduledSeconds = 0;  // pw x wm
};

// None means the zone finished normally.
enum class CancelReason : uint8_t {
  None, ZoneDeleted, ZoneInactive, OutputsChanged, ZoneInvalid, SwitchOff, Stalled
};

const char* cancelReasonName(CancelReason reason);

struct ZoneDuty {
  std::string key, name;      // name kept for the report even if the zone is deleted
  uint16_t scheduled_s = 0;   // max rule
  uint16_t manual_s = 0;      // added, consumed first
  uint16_t delivered_s = 0;
  uint32_t outputMask = 0;    // outputs when the duty was created
  bool pulsed = false;        // with lastPulse_ms: lets zones sharing an output take turns
  uint32_t lastPulse_ms = 0;

  uint16_t total() const { return scheduled_s + manual_s; }
};

struct Finished {
  std::string key, name;
  uint16_t delivered_s;
  uint16_t undelivered_s;     // seconds still owed when cancelled, 0 when done
  CancelReason reason;
};

class DutyLedger {
 public:
  DutyLedger(uint16_t maxTotalSeconds, uint16_t maxPulseSeconds);

  // Both return the seconds dropped by the total cap. A zone that ends up with 0 s finishes at once.
  uint16_t scheduleRun(const ZoneView& zone, uint16_t seconds, uint32_t now_ms);  // max rule
  uint16_t addManual(const ZoneView& zone, uint16_t seconds, uint32_t now_ms);    // sum

  bool manualBusy(const std::string& key) const;
  uint16_t nextPulseSeconds(const std::string& key) const;
  void recordPulse(const std::string& key, uint16_t seconds, uint32_t now_ms);
  void reconcile(const std::vector<ZoneView>& zones);
  void cancelAll(CancelReason reason);
  bool stalled(uint32_t now_ms, uint32_t limit_ms) const;
  bool idle() const { return duties.empty(); }
  const ZoneDuty* find(const std::string& key) const;
  const std::vector<ZoneDuty>& zones() const { return duties; }
  std::vector<Finished> drainFinished();

 private:
  ZoneDuty& entry(const ZoneView& zone);
  void finishIfDone(const std::string& key);
  void cancelAt(size_t index, CancelReason reason);

  uint16_t maxTotal;
  uint16_t maxPulse;
  std::vector<ZoneDuty> duties;
  std::vector<Finished> finished;
  uint32_t lastProgress_ms = 0;
};
