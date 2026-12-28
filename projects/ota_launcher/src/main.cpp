#include <Arduino.h>

#include "hal/ota_hal.h"
#include "hal/ps2_hal.h"
#include "hal/vs23s010_hal.h"

// Global instance required by hal/tiny_font.h
Vs23s010Hal video;

namespace {
Ps2Hal keyboard;
}

void setup() {
  Serial.begin(115200);
  delay(80);
  Serial.println();

  const bool videoReady = video.begin(VIDEO_STD_PAL != 0);
  if (videoReady) {
    video.setSpiClockHz(14000000UL);
  }
  keyboard.begin();

  Serial.printf("[OTA_LAUNCHER] boot video=%s devid=0x%04X heap=%lu\n",
                videoReady ? "OK" : "FAIL",
                static_cast<unsigned>(video.deviceId()),
                static_cast<unsigned long>(ESP.getFreeHeap()));

  OtaHal::runOtaPortal(video, keyboard);
}

void loop() {
  yield();
}
