////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This file contains the declaration for the IrrigationController class: one zone's outputs, loaded from plantConfig,
// and the blocking pulse that drives them. Whether and how long to pulse is decided by WakeLogic, not here.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef IRRIGATION_CONTROLLER_H
#define IRRIGATION_CONTROLLER_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <config.h>
#include <Board.h>

#include <vector>

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// CLASS IrrigationController
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class IrrigationController {
  private:
    std::vector<unsigned int> driver_pins; // [pp] output channels of the zone
    char name[MAX_GROUP_LENGTH];           // [pn] name of the group

    Board& board;

  public:
    explicit IrrigationController(Board& board);

    // Fills the instance from one plantConfig entry. Returns false if the entry fails verification.
    bool loadScheduleConfig(const JsonPair& groupPair);

    // Verify Configfile
    static bool verifyScheduleConfig(const JsonPair& groupPair, const Board& board);

    // One blocking pulse of at most max_active_time_sec, ending with all outputs off (I1).
    // Returns false without switching anything if any output is still cooling down (I3 hard guard).
    bool pulse(int seconds);

    // Resets all member variables to their default values
    void reset();

    uint32_t outputMask() const;
    const char* getName() const;
};

#endif
