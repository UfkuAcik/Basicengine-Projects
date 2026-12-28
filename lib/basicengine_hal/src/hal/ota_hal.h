#ifndef BASICENGINE_OTA_HAL_H
#define BASICENGINE_OTA_HAL_H

#include "hal/ps2_hal.h"
#include "hal/vs23s010_hal.h"

namespace OtaHal {
// Enters the Universal OTA & MicroSD Multi-App Launcher:
// - Reads saved Wi-Fi credentials from EEPROM (magic 0xBE202602), or falls
//   back to SoftAP "BasicEngine-OTA" (192.168.4.1, pass "basicengine").
// - Scans MicroSD /fw/*.bin (falling back to /) for offline firmware switching:
//   press 1-9 on PS/2 keyboard to flash from SD, R to rescan, ESC to reboot.
// - Serves a Web Portal on :80 with SD library, .bin upload (optionally saving
//   a copy to /fw/ on MicroSD), /update, and always-ready ArduinoOTA.
void runOtaPortal(Vs23s010Hal& video, Ps2Hal& keyboard,
                  const char* hostname = "basicengine");
} // namespace OtaHal

#endif
