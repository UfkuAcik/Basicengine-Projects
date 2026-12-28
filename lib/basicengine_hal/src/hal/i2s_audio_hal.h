#ifndef BASICENGINE_I2S_AUDIO_HAL_H
#define BASICENGINE_I2S_AUDIO_HAL_H

#include <Arduino.h>

class I2sAudioHal {
public:
  // An 8 kHz source is repeated to match the original 16 kHz I2S word rate.
  bool begin(uint32_t sampleRate);
  void end();
  // Accepts unsigned 8-bit PCM (0..255, with 128 as silence).
  size_t pushSamples8Bit(const uint8_t* samples, size_t count);
  void playSineTone(uint16_t freqHz, uint16_t durationMs);
  void playSilence();

private:
  uint32_t sampleRate_ = 0;
  uint32_t pendingWord_ = 0;
  uint8_t upsampleFactor_ = 1;
  uint8_t pendingRepeats_ = 0;
  bool pendingSample_ = false;
  bool initialized_ = false;
};

#endif
