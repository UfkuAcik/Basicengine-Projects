#ifndef BASICENGINE_PSX_HAL_H
#define BASICENGINE_PSX_HAL_H

#include <Arduino.h>

#include "vs23s010_hal.h"

struct PsxState {
  bool connected;
  uint8_t deviceType; // 0x41 = Digital, 0x73 = DualShock Analog
  uint16_t buttons;   // Active-high mask (inverted from PSX active-low)
  uint8_t rx;
  uint8_t ry;
  uint8_t lx;
  uint8_t ly;
};

class PsxHal {
public:
  bool begin(Vs23s010Hal& video);
  bool poll(PsxState& out);

private:
  uint8_t transferByte(uint8_t outByte);
  Vs23s010Hal* video_ = nullptr;
  bool initialized_ = false;
};

#endif
