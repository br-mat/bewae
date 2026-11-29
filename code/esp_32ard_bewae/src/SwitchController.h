////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// br-mat (c) 2023
// see gitHub for author info
//
// This file contains definition of switches class.
// Adding functionality to turn on/off parts of the system.
//
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef SWITCHCONTROLLER_H
#define SWITCHCONTROLLER_H

#include <ArduinoJson.h>
#include <FirmwareServices.h>

class SwitchController {
  private:
    String name; // device name

    // SWITCH VARIABLES: default to OFF — an unreadable config must never enable hardware
    bool main_switch = false; // main switch
    bool datalogging_switch = false; // dataloging switch
    bool irrigation_system_switch = false; // irrigation system switch
    bool placeholder3 = false; // switch

    FirmwareServices* helper;

  public:
    // Constructor
    SwitchController(FirmwareServices* helper);

    // SAVE SWITCH SETTINGS TO CONFIG FILE:
    bool saveSwitches();
    // Member function to update related data
    bool updateSwitches();

    // Getters
    String getName();
    bool getMainSwitch();
    bool getDataloggingSwitch();
    bool getIrrigationSystemSwitch();
    bool getPlaceholder3();

    // Setters
    void setMainSwitch(bool value);
    void setDataloggingSwitch(bool value);
    void setIrrigationSystemSwitch(bool value);
    void setPlaceholder3(bool value);
};


#endif