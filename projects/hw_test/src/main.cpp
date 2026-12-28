#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <math.h>
#include <stdio.h>

#include "hal/board_pins.h"
#include "hal/i2s_audio_hal.h"
#include "hal/ota_hal.h"
#include "hal/ps2_hal.h"
#include "hal/spi_bus.h"
#include "hal/vs23s010_hal.h"
#include "hal/tiny_font.h"

Vs23s010Hal video;

namespace {
constexpr uint8_t ColorBlack = 0x00;
constexpr uint8_t ColorWhite = 0xff;
constexpr uint8_t ColorYellow = 0x87;
constexpr uint8_t ColorGreen = 0x9c;
constexpr uint8_t ColorRed = 0xe2;
constexpr uint32_t SdTestBytes = 64UL * 1024UL;
constexpr uint16_t SdChunkBytes = 512;

enum class TestMode : uint8_t {
  Video = 1,
  Audio = 2,
  Sd = 3,
  Keyboard = 4
};

enum class SdTestResult : uint8_t {
  Pass,
  Fail,
  NoCard
};

enum class AudioAction : uint8_t {
  None,
  Tone,
  Sweep
};

I2sAudioHal audio;
Ps2Hal keyboard;
TestMode mode = TestMode::Video;
AudioAction audioAction = AudioAction::None;
SdTestResult sdResult = SdTestResult::NoCard;
uint64_t sdCapacityBytes = 0;
uint32_t sdWriteKbps = 0;
uint32_t sdReadKbps = 0;
uint32_t sdCrc = 0;
uint32_t lastPatternUpdate = 0;
uint16_t sweepFrequency = 200;
uint8_t toneChunksRemaining = 0;
uint32_t sineSamplePosition = 0;
bool videoReady = false;
bool videoPass = false;
bool audioReady = false;
bool sdMounted = false;
bool silenceMode = false;
bool sweepDescending = false;
uint8_t videoPattern = 0;
uint16_t movingLineX = 8;
uint8_t lastScancode = 0;
char lastAscii = 0;

void reportResult(const __FlashStringHelper* label, bool passed) {
  Serial.print(F("[TEST] "));
  Serial.print(label);
  Serial.println(passed ? F(": PASS") : F(": FAIL"));
}

uint8_t expectedSdByte(uint32_t offset) {
  return static_cast<uint8_t>((offset * 37U + 11U) & 0xffU);
}

uint32_t updateCrc32(uint32_t crc, uint8_t value) {
  crc ^= value;
  for (uint8_t bit = 0; bit < 8; ++bit) {
    crc = (crc >> 1) ^ (0xedb88320UL & (0U - (crc & 1U)));
  }
  return crc;
}

bool beginSdLease() {
  return SpiBus::acquireSdBus();
}

void endSdLease() {
  SpiBus::releaseSdBus();
}

SdTestResult runSdTest() {
  if (!beginSdLease()) {
    Serial.println(F("[SD] SPI bus busy: FAIL"));
    return SdTestResult::Fail;
  }

  if (!sdMounted) {
    sdMounted = SD.begin(BoardPins::MicroSdCs, SD_SCK_MHZ(10));
    if (!sdMounted) {
      sdMounted = SD.begin(BoardPins::MicroSdCs, SD_SCK_MHZ(4));
    }
  }
  if (!sdMounted) {
    endSdLease();
    sdCapacityBytes = 0;
    Serial.println(F("[SD] NO CARD"));
    return SdTestResult::NoCard;
  }

  sdCapacityBytes = SD.size64();
  static uint8_t ioBuffer[SdChunkBytes];
  uint32_t writeCrc = 0xffffffffUL;
  bool passed = true;

  File output = SD.open("/test.bin", "w");
  if (!output) {
    passed = false;
  }

  uint32_t writeStart = micros();
  if (passed) {
    for (uint32_t offset = 0; offset < SdTestBytes; offset += SdChunkBytes) {
      for (uint16_t i = 0; i < SdChunkBytes; ++i) {
        ioBuffer[i] = expectedSdByte(offset + i);
        writeCrc = updateCrc32(writeCrc, ioBuffer[i]);
      }
      if (output.write(ioBuffer, SdChunkBytes) != SdChunkBytes) {
        passed = false;
        break;
      }
      yield();
    }
    output.flush();
  }
  const uint32_t writeElapsed = micros() - writeStart;
  output.close();
  sdWriteKbps = writeElapsed
                    ? static_cast<uint32_t>(
                          (static_cast<uint64_t>(SdTestBytes) * 1000000ULL) /
                          (1024ULL * writeElapsed))
                    : 0;

  uint32_t readCrc = 0xffffffffUL;
  uint32_t readStart = micros();
  File input;
  if (passed) {
    input = SD.open("/test.bin", "r");
    if (!input || input.size() != SdTestBytes) {
      passed = false;
    }
  }

  if (passed) {
    for (uint32_t offset = 0; offset < SdTestBytes; offset += SdChunkBytes) {
      if (input.read(ioBuffer, SdChunkBytes) != SdChunkBytes) {
        passed = false;
        break;
      }
      for (uint16_t i = 0; i < SdChunkBytes; ++i) {
        if (ioBuffer[i] != expectedSdByte(offset + i)) {
          passed = false;
        }
        readCrc = updateCrc32(readCrc, ioBuffer[i]);
      }
      yield();
    }
  }
  const uint32_t readElapsed = micros() - readStart;
  input.close();
  sdReadKbps = readElapsed
                   ? static_cast<uint32_t>(
                         (static_cast<uint64_t>(SdTestBytes) * 1000000ULL) /
                         (1024ULL * readElapsed))
                   : 0;
  sdCrc = ~readCrc;
  passed = passed && (~writeCrc == sdCrc);
  endSdLease();

  Serial.printf("[SD] capacity=%llu MB CRC32=%08lX write=%lu KB/s "
                "read=%lu KB/s: %s\n",
                static_cast<unsigned long long>(sdCapacityBytes / 1048576ULL),
                static_cast<unsigned long>(sdCrc),
                static_cast<unsigned long>(sdWriteKbps),
                static_cast<unsigned long>(sdReadKbps),
                passed ? "PASS" : "FAIL");
  return passed ? SdTestResult::Pass : SdTestResult::Fail;
}

void showSdResult() {
  char line[32];
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  drawText(4, 4, "MICROSD TEST", ColorYellow, ColorBlack);
  if (sdResult == SdTestResult::NoCard) {
    drawText(4, 20, "STATUS: NO CARD", ColorYellow, ColorBlack);
  } else {
    drawText(4, 20, sdResult == SdTestResult::Pass ? "STATUS: PASS"
                                                  : "STATUS: FAIL",
             sdResult == SdTestResult::Pass ? ColorGreen : ColorRed,
             ColorBlack);
  }
  snprintf(line, sizeof(line), "CAP: %lu MB",
           static_cast<unsigned long>(sdCapacityBytes / 1048576ULL));
  drawText(4, 36, line, ColorWhite, ColorBlack);
  snprintf(line, sizeof(line), "CRC: %08lX",
           static_cast<unsigned long>(sdCrc));
  drawText(4, 52, line, ColorWhite, ColorBlack);
  snprintf(line, sizeof(line), "WRITE: %lu KB/S",
           static_cast<unsigned long>(sdWriteKbps));
  drawText(4, 68, line, ColorWhite, ColorBlack);
  snprintf(line, sizeof(line), "READ: %lu KB/S",
           static_cast<unsigned long>(sdReadKbps));
  drawText(4, 84, line, ColorWhite, ColorBlack);
  drawText(4, 104, "R: RETEST  1-4: MODE", ColorYellow, ColorBlack);
  video.swapBuffers();
}

void showAudioMenu(const char* status) {
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  drawText(4, 4, "AUDIO TEST", ColorYellow, ColorBlack);
  drawText(4, 20, "A: 1KHZ TONE / 2S", ColorWhite, ColorBlack);
  drawText(4, 36, "B: SWEEP 200HZ-4KHZ", ColorWhite, ColorBlack);
  drawText(4, 52, "C: SILENCE / NOISE", ColorWhite, ColorBlack);
  drawText(4, 76, status, ColorGreen, ColorBlack);
  drawText(4, 104, "1-4: MODE", ColorYellow, ColorBlack);
  video.swapBuffers();
}

void renderVideoPattern() {
  if (!videoReady) {
    return;
  }

  if (videoPattern == 0) {
    video.drawColorBars();
  } else if (videoPattern == 1) {
    for (uint8_t shade = 0; shade < 16; ++shade) {
      video.fillRect(static_cast<uint16_t>(shade * 16), 0, 16,
                     Vs23s010Hal::Height,
                     static_cast<uint8_t>(shade * 17));
    }
  } else {
    video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
    video.fillRect(0, 0, Vs23s010Hal::Width, 2, ColorYellow);
    video.fillRect(0, Vs23s010Hal::Height - 2, Vs23s010Hal::Width, 2,
                   ColorYellow);
    video.fillRect(0, 0, 2, Vs23s010Hal::Height, ColorYellow);
    video.fillRect(Vs23s010Hal::Width - 2, 0, 2, Vs23s010Hal::Height,
                   ColorYellow);
    video.fillRect(8, 8, Vs23s010Hal::Width - 16, 2, ColorWhite);
    video.fillRect(8, Vs23s010Hal::Height - 10, Vs23s010Hal::Width - 16, 2,
                   ColorWhite);
    video.fillRect(8, 8, 2, Vs23s010Hal::Height - 16, ColorWhite);
    video.fillRect(Vs23s010Hal::Width - 10, 8, 2,
                   Vs23s010Hal::Height - 16, ColorWhite);
    video.fillRect(movingLineX, 12, 2, Vs23s010Hal::Height - 24, ColorRed);
  }
  video.swapBuffers();
}

void showKeyboardScreen() {
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  drawText(4, 4, "PS/2 KEYBOARD", ColorYellow, ColorBlack);
  drawText(4, 24, "SCANCODE:", ColorWhite, ColorBlack);
  char line[24];
  snprintf(line, sizeof(line), "HEX: 0X%02X", lastScancode);
  drawText(4, 40, line, ColorGreen, ColorBlack);
  if (lastAscii >= 32 && lastAscii <= 126) {
    snprintf(line, sizeof(line), "ASCII: %c", lastAscii);
  } else {
    snprintf(line, sizeof(line), "ASCII: --");
  }
  drawText(4, 56, line, ColorGreen, ColorBlack);
  drawText(4, 72, "US KEYMAP", ColorWhite, ColorBlack);
  drawText(4, 104, "1-4: MODE", ColorYellow, ColorBlack);
  video.swapBuffers();
}

void renderCurrentMode() {
  switch (mode) {
  case TestMode::Video:
    renderVideoPattern();
    break;
  case TestMode::Audio:
    showAudioMenu(audioReady ? "READY" : "I2S INIT FAIL");
    break;
  case TestMode::Sd:
    showSdResult();
    break;
  case TestMode::Keyboard:
    showKeyboardScreen();
    break;
  }
}

void performAudioAction(char key) {
  if (!audioReady) {
    Serial.println(F("[AUDIO] I2S unavailable"));
    return;
  }

  silenceMode = false;
  if (key == 'A') {
    audioAction = AudioAction::Tone;
    toneChunksRemaining = 100;
    showAudioMenu("PLAYING 1KHZ / 2S");
  } else if (key == 'B') {
    audioAction = AudioAction::Sweep;
    sweepFrequency = 200;
    sweepDescending = false;
    showAudioMenu("SWEEP RUNNING");
  } else if (key == 'C') {
    audioAction = AudioAction::None;
    audio.playSilence();
    silenceMode = true;
    showAudioMenu("SILENCE ACTIVE");
  }
}

void playSineChunk(uint16_t frequency) {
  static uint8_t samples[32];
  constexpr uint16_t SampleCount = 160;
  for (uint16_t generated = 0; generated < SampleCount;) {
    const uint16_t remaining = SampleCount - generated;
    const uint8_t count = static_cast<uint8_t>(
        remaining < sizeof(samples) ? remaining : sizeof(samples));
    for (uint8_t i = 0; i < count; ++i) {
      const float phase =
          6.28318530718f * frequency * (sineSamplePosition + generated + i) /
          8000.0f;
      samples[i] = static_cast<uint8_t>(128.0f + 127.0f * sinf(phase));
    }

    size_t pushed = 0;
    while (pushed < count) {
      pushed += audio.pushSamples8Bit(samples + pushed, count - pushed);
      if (pushed < count) {
        yield();
      }
    }
    generated += count;
  }
  sineSamplePosition += SampleCount;
}

void serviceAudioAction() {
  if (!audioReady || mode != TestMode::Audio ||
      audioAction == AudioAction::None) {
    return;
  }

  if (audioAction == AudioAction::Tone) {
    playSineChunk(1000);
    if (--toneChunksRemaining == 0) {
      audioAction = AudioAction::None;
    }
  } else {
    playSineChunk(sweepFrequency);
    if (!sweepDescending && sweepFrequency < 4000) {
      sweepFrequency += 100;
    } else if (!sweepDescending) {
      sweepDescending = true;
      sweepFrequency = 3900;
    } else {
      if (sweepFrequency <= 200) {
        audioAction = AudioAction::None;
        sweepDescending = false;
      } else {
        sweepFrequency -= 100;
      }
    }
  }

  if (audioAction == AudioAction::None) {
    audio.playSilence();
    showAudioMenu("READY");
  }
}

void selectMode(TestMode selected) {
  if (mode == selected) {
    return;
  }
  if (mode == TestMode::Audio &&
      (audioAction != AudioAction::None || silenceMode) && audioReady) {
    audioAction = AudioAction::None;
    sweepDescending = false;
    audio.playSilence();
  }
  mode = selected;
  silenceMode = false;
  Serial.printf("[MODE] %u\n", static_cast<unsigned>(mode));
  renderCurrentMode();
}

void processKeyEvent(const Ps2KeyEvent& key) {
  if (!key.pressed) {
    return;
  }
  lastScancode = key.scancode;
  lastAscii = key.ascii;

  if (mode == TestMode::Keyboard) {
    if (key.ascii >= 32 && key.ascii <= 126) {
      Serial.printf("[KEY] SCANCODE=0x%02X ASCII=%c\n", key.scancode,
                    key.ascii);
    } else {
      Serial.printf("[KEY] SCANCODE=0x%02X ASCII=--\n", key.scancode);
    }
    showKeyboardScreen();
  }

  const char ascii = key.ascii;
  char action = ascii;
  if (action >= 'a' && action <= 'z') {
    action = static_cast<char>(action - 'a' + 'A');
  }
  if (action == 'O' || (!key.extended && key.scancode == 0x07)) {
    if (audioReady) {
      audio.end();
    }
    OtaHal::runOtaPortal(video, keyboard);
    return;
  }
  if (ascii >= '1' && ascii <= '4') {
    selectMode(static_cast<TestMode>(ascii - '0'));
    return;
  }

  if (mode == TestMode::Video && ascii == ' ') {
    videoPattern = static_cast<uint8_t>((videoPattern + 1) % 3);
    Serial.printf("[VIDEO] pattern=%u\n", videoPattern + 1);
    renderVideoPattern();
  } else if (mode == TestMode::Audio &&
             (action == 'A' || action == 'B' || action == 'C')) {
    performAudioAction(action);
  } else if (mode == TestMode::Sd && action == 'R') {
    Serial.println(F("[SD] retest"));
    sdResult = runSdTest();
    showSdResult();
  }
}

void showBootSummary() {
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  drawText(4, 4, "BOOT SELF-TEST", ColorYellow, ColorBlack);
  drawText(4, 24, videoPass ? "VS23: PASS" : "VS23: FAIL",
           videoPass ? ColorGreen : ColorRed, ColorBlack);
  const char* sdText = sdResult == SdTestResult::Pass
                           ? "SD: PASS"
                           : (sdResult == SdTestResult::NoCard ? "SD: NO CARD"
                                                              : "SD: FAIL");
  drawText(4, 40, sdText,
           sdResult == SdTestResult::Pass
               ? ColorGreen
               : (sdResult == SdTestResult::NoCard ? ColorYellow : ColorRed),
           ColorBlack);
  drawText(4, 56, audioReady ? "I2S: PASS" : "I2S: FAIL",
           audioReady ? ColorGreen : ColorRed, ColorBlack);
  drawText(4, 72, "PS/2: READY", ColorGreen, ColorBlack);
  drawText(4, 104, "1-4: SELECT MODE", ColorWhite, ColorBlack);
  video.swapBuffers();
}
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println(F("[TEST] BASIC Engine hardware test start"));

  Serial.println(F("[VS23] begin"));
  videoReady = video.begin(VIDEO_STD_PAL != 0);
  videoPass = videoReady && video.testVramPattern();
  reportResult(F("VS23S010"), videoPass);
  if (videoReady) {
    video.drawColorBars();
    video.swapBuffers();
  }

  Serial.println(F("[SD] mount and 64 KB read/write test"));
  sdResult = runSdTest();

  Serial.println(F("[AUDIO] I2S 8 kHz, 1 kHz tone for 500 ms"));
  audioReady = audio.begin(8000);
  reportResult(F("I2S init"), audioReady);
  if (audioReady) {
    audio.playSineTone(1000, 500);
    audio.playSilence();
  }

  Serial.println(F("[PS2] begin"));
  keyboard.begin();
  Serial.println(F("[PS2] READY"));

  if (videoReady) {
    showBootSummary();
    delay(2500);
    mode = TestMode::Video;
    videoPattern = 0;
    renderCurrentMode();
  }
  Serial.println(F("[TEST] interactive: 1=VIDEO 2=AUDIO 3=SD 4=PS2"));
}

void loop() {
  bool keyStateChanged = false;
  Ps2KeyEvent key;
  while (keyboard.available()) {
    if (keyboard.readKey(key)) {
      processKeyEvent(key);
    }
    keyStateChanged = true;
    yield();
  }

  if (mode == TestMode::Video && videoPattern == 2 &&
      millis() - lastPatternUpdate >= 50) {
    lastPatternUpdate = millis();
    movingLineX = static_cast<uint16_t>(movingLineX + 3);
    if (movingLineX > Vs23s010Hal::Width - 10) {
      movingLineX = 10;
    }
    renderVideoPattern();
  }
  serviceAudioAction();
  if (mode == TestMode::Audio && silenceMode && !keyStateChanged) {
    audio.playSilence();
  }
  yield();
}
