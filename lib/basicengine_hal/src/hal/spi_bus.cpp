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
inline void enableMisoPullup() {
  // SPI.begin() sets GPIO12 (MISO) to SPECIAL and clears GPFPU; keep pull-up
  // enabled so undriven MISO idles HIGH (0xFF) for SD card CMD0 responses.
  GPF(BoardPins::SpiMiso) |= (1U << GPFPU);
}
}

#if defined(SD_CHIP_SELECT_MODE) && SD_CHIP_SELECT_MODE == 1
// Overrides weak symbols in ESP8266SdFat (C++ linkage, SdCsPin_t == uint8_t).
void sdCsInit(uint8_t pin) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
  enableMisoPullup();
}

void sdCsWrite(uint8_t pin, bool level) {
  enableMisoPullup();
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  digitalWrite(pin, level);
}
#endif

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
  enableMisoPullup();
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

bool acquireSdBus() {
  begin();
  if (!acquire(SpiOwner::Sd)) {
    return false;
  }

  // Keep both chip selects deasserted and clock 80 idle cycles at <=400 kHz
  // so the SD card returns to SPI idle cleanly after VS23S010 activity.
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  enableMisoPullup();
  SPI.beginTransaction(SPISettings(400000UL, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 10; ++i) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
  return true;
}

void releaseSdBus() {
  if (owner != SpiOwner::Sd) {
    return;
  }

  // Clock 64 idle cycles with both chip selects HIGH so the SD card cleanly
  // tristates DO before VS23S010 resumes high-speed SPI traffic.
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  enableMisoPullup();
  SPI.beginTransaction(SPISettings(400000UL, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 8; ++i) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();

  SPI.setHwCs(false);
  release(SpiOwner::Sd);
}
}
