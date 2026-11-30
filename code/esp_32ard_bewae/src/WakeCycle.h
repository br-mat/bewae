////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// WakeCycle: the IO shell of one wake. It gathers the inputs (clock, sync, switches, zones), hands them to WakeLogic
// and executes what WakeLogic answers: marker writes, manual-request claims, sensing, pulses, reports and sleep.
// It makes no watering decision of its own (refactor/wake-cycle-plan.md, 6.9, D12).
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Arduino.h>
#include <InfluxDbClient.h>

#include <string>
#include <vector>

#include "Board.h"
#include "FirmwareServices.h"
#include "IrrigationController.h"
#include "ReportQueue.h"
#include "WakeLogic.h"

// WakeLogic limits from config.h.
Limits wakeLimits();

class WakeCycle {
 public:
  WakeCycle(WakeLogic& logic, Board& board, FirmwareServices& services, InfluxDBClient& influx, long (*sense)());

  void runOnce();

 private:
  struct LoadedZone {
    std::string key;
    IrrigationController controller;
  };

  WakeInputs gather();
  void readZones(WakeInputs& in);
  void claimManual(const WakeInputs& in);
  void claimRequests(const WakeInputs& in, const std::vector<std::string>& keys);
  void runPass(const WakeInputs& in);
  void queueReports(const std::vector<Finished>& done);
  void flushReports();
  void storeMarkerIfDirty();
  void sleep(const SleepPlan& plan);
  void flushLog();
  IrrigationController* controller(const std::string& key);

  WakeLogic& logic;
  Board& board;
  FirmwareServices& services;
  InfluxDBClient& influx;
  long (*sense)();
  ReportQueue reports;
  std::vector<LoadedZone> zones;   // controllers of the zones that passed verification this wake
};
