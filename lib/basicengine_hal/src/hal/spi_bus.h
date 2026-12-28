#ifndef BASICENGINE_SPI_BUS_H
#define BASICENGINE_SPI_BUS_H

#include <stdint.h>

namespace SpiBus {
void begin();
void setVideoClockHz(uint32_t hz);
bool beginVideoSpi();
void endVideoSpi();
bool beginSdSpi();
void endSdSpi();
bool acquireSdBus();
void releaseSdBus();
}

#endif
