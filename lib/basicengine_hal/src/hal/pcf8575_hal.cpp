#include "pcf8575_hal.h"

#include <Wire.h>

bool Pcf8575Hal::begin(uint32_t clockHz, uint8_t address) {
  address_ = address;
  Wire.begin(BoardPins::I2cSda, BoardPins::I2cScl);
  Wire.setClock(clockHz);
  initialized_ = true;
  return probe();
}

bool Pcf8575Hal::setClockHz(uint32_t clockHz) {
  if (!initialized_ || clockHz == 0) {
    return false;
  }
  Wire.setClock(clockHz);
  return true;
}

bool Pcf8575Hal::probe() {
  if (!initialized_) {
    return false;
  }
  Wire.beginTransmission(address_);
  return Wire.endTransmission() == 0;
}

bool Pcf8575Hal::read16(uint16_t& state) {
  if (!initialized_) {
    return false;
  }
  const uint8_t count = Wire.requestFrom(static_cast<uint8_t>(address_),
                                         static_cast<uint8_t>(2));
  if (count != 2 || Wire.available() < 2) {
    return false;
  }
  const uint8_t low = Wire.read();
  const uint8_t high = Wire.read();
  state = static_cast<uint16_t>(low | (static_cast<uint16_t>(high) << 8));
  return true;
}

bool Pcf8575Hal::write16(uint16_t state) {
  if (!initialized_) {
    return false;
  }
  Wire.beginTransmission(address_);
  Wire.write(static_cast<uint8_t>(state & 0xFFU));
  Wire.write(static_cast<uint8_t>((state >> 8) & 0xFFU));
  if (Wire.endTransmission() != 0) {
    return false;
  }
  outputState_ = state;
  return true;
}

bool Pcf8575Hal::readPin(uint8_t pin, bool& high) {
  if (pin > 15) {
    return false;
  }
  uint16_t state = 0;
  if (!read16(state)) {
    return false;
  }
  high = (state & (1U << pin)) != 0;
  return true;
}

bool Pcf8575Hal::writePin(uint8_t pin, bool high) {
  if (pin > 15) {
    return false;
  }
  uint16_t next = outputState_;
  if (high) {
    next |= static_cast<uint16_t>(1U << pin);
  } else {
    next &= static_cast<uint16_t>(~(1U << pin));
  }
  return write16(next);
}
