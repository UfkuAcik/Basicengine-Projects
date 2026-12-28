#ifndef BASICENGINE_BOARD_PINS_H
#define BASICENGINE_BOARD_PINS_H

#include <Arduino.h>

namespace BoardPins {
constexpr uint8_t SpiSck = 14;
constexpr uint8_t SpiMiso = 12;
constexpr uint8_t SpiMosi = 13;
constexpr uint8_t Vs23Cs = 15;
constexpr uint8_t MicroSdCs = 16;
constexpr uint8_t Vs23BlockFinished = 2;
constexpr uint8_t I2sData = 3;
constexpr uint8_t Ps2Clock = 4;
constexpr uint8_t Ps2Data = 5;
constexpr uint8_t I2cSda = 2;
constexpr uint8_t I2cScl = 0;
constexpr uint8_t Pcf8575Address = 0x20;
constexpr uint8_t Vs23PsxDataPin = 0; // PIO4 (U1 pin 20)
constexpr uint8_t Vs23PsxCmdPin = 1;  // PIO5 (U1 pin 19)
constexpr uint8_t Vs23PsxAttPin = 2;  // PIO6 (U1 pin 41)
constexpr uint8_t Vs23PsxClkPin = 3;  // PIO7 (U1 pin 42)
}

// I2S reserves GPIO3 (U0RXD); UART TX on GPIO1 remains available.

#endif
