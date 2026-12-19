#include "spi_bus.h"

#include <Arduino.h>
#include <SPI.h>

#include "board_pins.h"

namespace {
enum class SpiOwner : uint8_t {
  None,
  Video,
  Sd
};

volatile SpiOwner owner = SpiOwner::None;
bool initialized = false;
uint32_t videoClockHz = 11000000;

bool acquire(SpiOwner requestedOwner) {
  noInterrupts();
  const bool available = owner == SpiOwner::None;
  if (available) {
    owner = requestedOwner;
  }
  interrupts();
  return available;
}

void release(SpiOwner requestedOwner) {
  noInterrupts();
  if (owner == requestedOwner) {
    owner = SpiOwner::None;
  }
  interrupts();
}
}

namespace SpiBus {
void begin() {
  if (initialized) {
    return;
  }

  pinMode(BoardPins::Vs23Cs, OUTPUT);
  pinMode(BoardPins::MicroSdCs, OUTPUT);
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  SPI.begin();
  SPI.setHwCs(false);
  SPI.setBitOrder(MSBFIRST);
  SPI.setDataMode(SPI_MODE0);
  SPI.setFrequency(11000000);
  initialized = true;
}

void setVideoClockHz(uint32_t hz) {
  if (hz != 0) {
    videoClockHz = hz;
  }
}

bool beginVideoSpi() {
  begin();
  if (!acquire(SpiOwner::Video)) {
    return false;
  }

  digitalWrite(BoardPins::MicroSdCs, HIGH);
  SPI.beginTransaction(SPISettings(videoClockHz, MSBFIRST, SPI_MODE0));
  digitalWrite(BoardPins::Vs23Cs, LOW);
  return true;
}

void endVideoSpi() {
  if (owner != SpiOwner::Video) {
    return;
  }

  digitalWrite(BoardPins::Vs23Cs, HIGH);
  SPI.endTransaction();
  release(SpiOwner::Video);
}

bool beginSdSpi() {
  begin();
  if (!acquire(SpiOwner::Sd)) {
    return false;
  }

  digitalWrite(BoardPins::Vs23Cs, HIGH);
  SPI.beginTransaction(SPISettings(10000000, MSBFIRST, SPI_MODE0));
  digitalWrite(BoardPins::MicroSdCs, LOW);
  return true;
}

void endSdSpi() {
  if (owner != SpiOwner::Sd) {
    return;
  }

  digitalWrite(BoardPins::MicroSdCs, HIGH);
  SPI.endTransaction();
  release(SpiOwner::Sd);
}
}
