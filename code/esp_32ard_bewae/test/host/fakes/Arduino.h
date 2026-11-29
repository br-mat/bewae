#pragma once

#include <stdint.h>

constexpr int INPUT = 0;
constexpr int OUTPUT = 1;
constexpr int LOW = 0;
constexpr int HIGH = 1;
constexpr int MSBFIRST = 1;

void pinMode(int pin, int mode);
void digitalWrite(int pin, int level);
void shiftOut(int dataPin, int clockPin, int order, uint8_t value);
int analogRead(int pin);
void delay(unsigned long milliseconds);
void delayMicroseconds(unsigned int microseconds);
