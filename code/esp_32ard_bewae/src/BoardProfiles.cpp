#include "BoardProfiles.h"
#include <Arduino.h>

int Board::readAnalog(int gpiopin)
{
    // test given pin
    if(!checkAnalogPin(gpiopin)){
      return -1;
    }

    pinMode(gpiopin, INPUT); // make sure pin is on input mode
    delayMicroseconds(50);

    int num = 15;
    float mean = 0;
    // throw away
    for(int j = 0; j<5; j++){
        analogRead(gpiopin); // Read the value from the specified pin
        delayMicroseconds(50);
    }

    // take mean
    for(int j = 0; j<num; j++){
        mean += analogRead(gpiopin); // Read the value from the specified pin
        delayMicroseconds(100);
    }

    float resultf = (mean/(float)num)+0.5f;
    return (int)resultf;
}

void Helper_config1_Board1v3838::applyOutputs(uint32_t val) {
  // invert val if needed
  if (INVERT_SHIFTOUT) {
    val = ~val;  // Invert the value if the invert flag is set
  }

  // Split the long value into two bytes
  uint8_t highByte = (val >> 8) & 0xFF;
  uint8_t lowByte = val & 0xFF;

  shiftOut(Pins::DATA_SHFT, Pins::SH_CP_SHFT, MSBFIRST, highByte);
  shiftOut(Pins::DATA_SHFT, Pins::SH_CP_SHFT, MSBFIRST, lowByte);

  digitalWrite(Pins::ST_CP_SHFT, LOW);
  digitalWrite(Pins::ST_CP_SHFT, HIGH);
  digitalWrite(Pins::ST_CP_SHFT, LOW);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: deactivate the modules, prepare for sleep & setting mux to "lowpower standby" mode:
void Helper_config1_Board1v3838::prepareSleep(){
  digitalWrite(Pins::PWM, LOW);     //pulls vent pwm pin low
  digitalWrite(Pins::SW_SENS, LOW);  //deactivates sensors
  digitalWrite(Pins::SW_SENS2, LOW);      //deactivates energy hungry devices
  digitalWrite(Pins::SW_3_3V, LOW);      //deactivates energy hungry devices
  delay(1);
  digitalWrite(Pins::EN_MUX_1 , HIGH);    //deactivates mux 1 on HIGH
  digitalWrite(Pins::S0_MUX_1 , HIGH);    // pull high to avoid leakage over mux controll pins (which happens for some reason?!)
  digitalWrite(Pins::S1_MUX_1 , HIGH);    // pull high to avoid leakage over mux controll pins (which happens for some reason?!)
  digitalWrite(Pins::S2_MUX_1, HIGH);    // pull high to avoid leakage over mux controll pins (which happens for some reason?!)
  digitalWrite(Pins::S3_MUX_1 , HIGH);    // pull high to avoid leakage over mux controll pins (which happens for some reason?!)

}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int Helper_config1_Board1v3838::readMux(int channel) {
  if (channel < 0 || channel >= 16) return -1;
  enableSensor();
  enablePeripherals();
  delay(100);

  const uint8_t selectionPins[] = {S0_MUX_1, S1_MUX_1, S2_MUX_1, S3_MUX_1};
  digitalWrite(EN_MUX_1, HIGH);
  delay(1);
  for (int i = 0; i < 4; ++i) {
    digitalWrite(selectionPins[i], (channel >> i) & 1);
  }
  delay(100);
  digitalWrite(EN_MUX_1, LOW);
  delay(250);
  const int value = readAnalog(SIG_MUX_1);
  delayMicroseconds(10);
  digitalWrite(EN_MUX_1, HIGH);
  return value;
}

// Activate system
void Helper_config1_Board1v3838::enablePeripherals() {
  digitalWrite(Pins::SW_3_3V, HIGH); digitalWrite(Pins::SW_SENS, HIGH);
  enableSensor();
  delay(50); // give shift register time to react
  applyOutputs(0);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Disable system
void Helper_config1_Board1v3838::disablePeripherals() {
    digitalWrite(Pins::SW_3_3V, LOW); delay(25);
    applyOutputs(0);
    digitalWrite(Pins::SW_SENS, LOW);
    disableSensor();
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Activate additional sensor rail
void Helper_config1_Board1v3838::enableSensor() {
  digitalWrite(Pins::SW_SENS2, HIGH);
  digitalWrite(Pins::SW_3_3V, HIGH);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Disable additional sensor rail
void Helper_config1_Board1v3838::disableSensor() {
  digitalWrite(Pins::SW_SENS2, LOW);
  digitalWrite(Pins::SW_3_3V, LOW);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// set pins to mode
void Helper_config1_Board1v3838::begin() {
    for (auto pin : this->output_pins) {
        pinMode(pin, OUTPUT);
    }
    for (auto pin : this->input_pins) {
        pinMode(pin, INPUT);
    }
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: check if give pin is valid
bool Helper_config1_Board1v3838::checkAnalogPin(int pin) const {
  return pin == SIG_MUX_1;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Helper_config1_Board5v5::applyOutputs(uint32_t val) {
  // init register
  digitalWrite(Pins::SW_3_3V, LOW);
  digitalWrite(Pins::SH_CP_SHFT, LOW); //make sure clock is low so rising-edge triggers
  digitalWrite(Pins::ST_CP_SHFT, LOW);
  digitalWrite(Pins::DATA_SHFT, LOW);
  delayMicroseconds(100);
  digitalWrite(Pins::SW_3_3V, HIGH);

  // invert val if needed
  if (INVERT_SHIFTOUT) {
    val = ~val;  // Invert the value if the invert flag is set
  }

  uint8_t highByte = (val >> 8) & 0xFF;
  uint8_t lowByte = val & 0xFF;

  shiftOut(Pins::DATA_SHFT, Pins::SH_CP_SHFT, MSBFIRST, highByte);
  shiftOut(Pins::DATA_SHFT, Pins::SH_CP_SHFT, MSBFIRST, lowByte);

  digitalWrite(Pins::ST_CP_SHFT, LOW);
  digitalWrite(Pins::ST_CP_SHFT, HIGH);
  digitalWrite(Pins::ST_CP_SHFT, LOW);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Helper_config1_Board5v5::prepareSleep() {
  digitalWrite(Pins::PWM, LOW);     //pulls vent pwm pin low
  digitalWrite(Pins::SW_SENS, LOW);  //deactivates sensors
  digitalWrite(Pins::SW_SENS2, LOW);      //deactivates energy hungry devices
  digitalWrite(Pins::SW_3_3V, LOW);      //deactivates energy hungry devices
  delay(1);

}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Activate system
void Helper_config1_Board5v5::enablePeripherals() {
  digitalWrite(Pins::SW_3_3V, HIGH); digitalWrite(Pins::SW_SENS, HIGH);
  delay(50); // give shift register time to react
  applyOutputs(0);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Disable system
void Helper_config1_Board5v5::disablePeripherals() {
    digitalWrite(Pins::SW_3_3V, LOW); delay(25);
    applyOutputs(0);
    digitalWrite(Pins::SW_SENS, LOW);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Activate additional sensor rail
void Helper_config1_Board5v5::enableSensor() {
  digitalWrite(Pins::SW_SENS2, HIGH);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Disable additional sensor rail
void Helper_config1_Board5v5::disableSensor() {
  digitalWrite(Pins::SW_SENS2, LOW);
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// set pins to mode
void Helper_config1_Board5v5::begin() {
    for (auto pin : this->output_pins) {
        pinMode(pin, OUTPUT);
    }
    for (auto pin : this->input_pins) {
        pinMode(pin, INPUT);
    }
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////

//Function: check if give pin is valid
bool Helper_config1_Board5v5::checkAnalogPin(int pin) const {
  for (uint8_t candidate : analog_pins) {
    if (pin == candidate) return true;
  }
  return false;
}
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////
