////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// ReportQueue: watering reports waiting for InfluxDB. Entries keep their own timestamp, so a report sent after a
// Wi-Fi outage still lands at the time the zone finished. Pure logic, runs in the host tests.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <deque>
#include <functional>
#include <string>

// time(nullptr) before this (2025-01-01 UTC) means NTP never set the system clock.
constexpr int64_t kMinPlausibleEpoch = 1735689600;

struct Report {
  std::string name;   // zone name = InfluxDB measurement, field "watering"
  uint16_t seconds;
  uint32_t epoch;     // 0 = unknown, the server stamps the point on arrival
  uint16_t seq = 0;   // position within one wake, added in ns so two reports never share a timestamp
};

// Epoch for a report, or 0 if the system clock is not plausibly set.
uint32_t epochOrZero(int64_t now);

// InfluxDB timestamp: the client has no write precision set, so the server reads nanoseconds.
// 0 means "don't set a timestamp".
uint64_t timestampNs(const Report& report);

class ReportQueue {
 public:
  explicit ReportQueue(size_t capacity);

  // Returns false if the queue was full and the oldest entry was dropped to make room.
  bool push(const Report& report);

  // Sends entries oldest first. Stops at the first failed send and keeps it and everything after it.
  // Returns the number of entries sent.
  size_t flush(const std::function<bool(const Report&)>& send);

  size_t size() const { return entries.size(); }
  bool empty() const { return entries.empty(); }
  const Report& front() const { return entries.front(); }

 private:
  size_t capacity;
  std::deque<Report> entries;
};
