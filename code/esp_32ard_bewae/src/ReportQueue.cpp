#include "ReportQueue.h"

uint32_t epochOrZero(int64_t now) {
  if (now < kMinPlausibleEpoch || now > (int64_t)UINT32_MAX) return 0;
  return (uint32_t)now;
}

uint64_t timestampNs(const Report& report) {
  if (report.epoch == 0) return 0;
  return (uint64_t)report.epoch * 1000000000ULL + report.seq;
}

ReportQueue::ReportQueue(size_t capacity) : capacity(capacity > 0 ? capacity : 1) {}

bool ReportQueue::push(const Report& report) {
  bool kept = true;
  if (entries.size() >= capacity) {
    entries.pop_front();
    kept = false;
  }
  entries.push_back(report);
  return kept;
}

size_t ReportQueue::flush(const std::function<bool(const Report&)>& send) {
  size_t sent = 0;
  while (!entries.empty() && send(entries.front())) {
    entries.pop_front();
    ++sent;
  }
  return sent;
}
