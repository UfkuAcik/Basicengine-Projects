#ifndef BASICENGINE_PCF8575_HAL_H
#define BASICENGINE_PCF8575_HAL_H

#include <Arduino.h>

#include "board_pins.h"

class Pcf8575Hal {
public:
  bool begin(uint32_t clockHz = 100000UL,
             uint8_t address = BoardPins::Pcf8575Address);
  bool setClockHz(uint32_t clockHz);
  bool probe();
  bool read16(uint16_t& state);
  bool write16(uint16_t state);
  bool readPin(uint8_t pin, bool& high);
  bool writePin(uint8_t pin, bool high);
  uint16_t lastOutput() const { return outputState_; }
  uint8_t address() const { return address_; }

private:
  uint8_t address_ = BoardPins::Pcf8575Address;
  uint16_t outputState_ = 0xFFFF;
  bool initialized_ = false;
};

#endif
