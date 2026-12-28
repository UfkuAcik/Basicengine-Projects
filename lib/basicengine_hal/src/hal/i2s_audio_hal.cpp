#include "i2s_audio_hal.h"

#include <math.h>

#include <eagle_soc.h>
#include <ets_sys.h>
#include <esp8266_undocumented.h>

namespace {
constexpr uint32_t I2sBase = 0x60000e00UL;
constexpr uint32_t SlcBase = 0x60000b00UL;
constexpr uint32_t SamplesPerDmaBuffer = 160;
constexpr uint32_t OriginalSampleRate = 16000;
constexpr uint32_t DmaBufferBytes = SamplesPerDmaBuffer * sizeof(uint32_t);
constexpr uint32_t PdmSilence = 0x55555555UL;
constexpr uint32_t SlcInterruptNumber = 1;
constexpr uint32_t I2sBckDivMask = 0x3f;
constexpr uint32_t I2sBckDivShift = 22;
constexpr uint32_t I2sClkmDivMask = 0x3f;
constexpr uint32_t I2sClkmDivShift = 16;
constexpr uint32_t I2sResetMask = 0x0f;
constexpr uint32_t I2sRightFirst = BIT(6);
constexpr uint32_t I2sMsbRight = BIT(7);
constexpr uint32_t I2sReceiveSlaveMode = BIT(5);
constexpr uint32_t I2sReceiveMsbShift = BIT(11);
constexpr uint32_t I2sTransmitMsbShift = BIT(10);
constexpr uint32_t I2sDmaEnable = BIT(12);
constexpr uint32_t I2sTxStart = BIT(8);
constexpr uint32_t SlcRxlLinkStart = BIT(29);
constexpr uint32_t SlcRxlLinkStop = BIT(28);
constexpr uint32_t SlcRxlLinkAddressMask = 0x000fffffUL;
constexpr uint32_t SlcEofDescriptorAddress = SlcBase + 0x48;
constexpr uint32_t SlcInterruptMask = BIT(17);

struct DmaDescriptor {
  uint32_t blocksize : 12;
  uint32_t datalen : 12;
  uint32_t unused : 5;
  uint32_t sub_sof : 1;
  uint32_t eof : 1;
  uint32_t owner : 1;
  uint32_t* buffer;
  DmaDescriptor* next;
};

alignas(4) uint32_t dmaSamples[2][SamplesPerDmaBuffer];
DmaDescriptor dmaDescriptors[2] = {
    {DmaBufferBytes, DmaBufferBytes, 0, 0, 1, 1, dmaSamples[0],
     &dmaDescriptors[1]},
    {DmaBufferBytes, DmaBufferBytes, 0, 0, 1, 1, dmaSamples[1],
     &dmaDescriptors[0]},
};
volatile uint32_t* writableBuffer = nullptr;
volatile uint16_t writablePosition = SamplesPerDmaBuffer;
volatile bool driverRunning = false;

const uint32_t Pwm5Bit[32] PROGMEM = {
    0x00000010, 0x00000410, 0x00400410, 0x00400c10, 0x00500c10, 0x00d00c10,
    0x20d00c10, 0x21d00c10, 0x21d80c10, 0xa1d80c10, 0xa1d80d10, 0xa1d80d30,
    0xa1dc0d30, 0xa1dc8d30, 0xb1dc8d30, 0xb9dc8d30, 0xb9fc8d30, 0xbdfc8d30,
    0xbdfe8d30,     0xbdfe8d32, 0xbdfe8d33, 0xbdfecd33, 0xfdfecd33, 0xfdfecd73,
    0xfdfedd73, 0xfffedd73, 0xfffedd7b, 0xfffefd7b, 0xfffffd7b, 0xfffffdfb,
    0xfffffffb, 0xffffffff};

inline volatile uint32_t& reg(uint32_t base, uint32_t offset) {
  return *reinterpret_cast<volatile uint32_t*>(base + offset);
}

uint32_t pwmSample(uint8_t sample) {
  if (sample == 128) {
    return PdmSilence;
  }
  const uint8_t level = static_cast<uint8_t>(
      (static_cast<uint16_t>(sample) * 31U + 127U) / 255U);
  return pgm_read_dword(&Pwm5Bit[level]);
}

void IRAM_ATTR slcIsr(void*, void*) {
  *reinterpret_cast<volatile uint32_t*>(SlcBase + 0x10) = 0xffffffff;
  DmaDescriptor* finished =
      reinterpret_cast<DmaDescriptor*>(
          *reinterpret_cast<volatile uint32_t*>(SlcEofDescriptorAddress));
  if (finished) {
    for (uint16_t i = 0; i < SamplesPerDmaBuffer; ++i) {
      finished->buffer[i] = PdmSilence;
    }
    writableBuffer = finished->buffer;
    writablePosition = 0;
  }
}

bool chooseClockDividers(uint32_t sampleRate, uint32_t& bckDivider,
                         uint32_t& clkmDivider) {
  if (sampleRate == 0) {
    return false;
  }

  uint64_t bestError = UINT64_MAX;
  bool found = false;
  for (uint32_t bck = 6; bck <= I2sBckDivMask; ++bck) {
    for (uint32_t clkm = 1; clkm <= I2sClkmDivMask; ++clkm) {
      const uint32_t actualRate = 160000000UL / (32UL * bck * clkm);
      const uint64_t error = actualRate > sampleRate
                                 ? actualRate - sampleRate
                                 : sampleRate - actualRate;
      if (error < bestError) {
        bestError = error;
        bckDivider = bck;
        clkmDivider = clkm;
        found = true;
        if (error == 0) {
          return true;
        }
      }
    }
  }
  return found && bestError * 100 <= static_cast<uint64_t>(sampleRate) * 2;
}

void fillDmaBuffers(uint32_t value) {
  for (uint8_t buffer = 0; buffer < 2; ++buffer) {
    for (uint16_t i = 0; i < SamplesPerDmaBuffer; ++i) {
      dmaSamples[buffer][i] = value;
    }
  }
}

bool appendWord(uint32_t value) {
  noInterrupts();
  const uint16_t position = writablePosition;
  if (!driverRunning || position >= SamplesPerDmaBuffer || !writableBuffer) {
    interrupts();
    return false;
  }
  writableBuffer[position] = value;
  writablePosition = position + 1;
  interrupts();
  return true;
}
}

bool I2sAudioHal::begin(uint32_t sampleRate) {
  if (initialized_) {
    return true;
  }

  uint32_t bckDivider = 0;
  uint32_t clkmDivider = 0;
  const uint32_t hardwareSampleRate =
      sampleRate == 8000 ? OriginalSampleRate : sampleRate;
  if (!chooseClockDividers(hardwareSampleRate, bckDivider, clkmDivider)) {
    return false;
  }

  fillDmaBuffers(PdmSilence);
  writableBuffer = nullptr;
  writablePosition = SamplesPerDmaBuffer;
  driverRunning = true;
  pendingRepeats_ = 0;
  pendingSample_ = false;
  pendingWord_ = 0;
  upsampleFactor_ = sampleRate == 8000 ? 2 : 1;

  reg(SlcBase, 0x10) = 0;
  reg(SlcBase, 0x00) = BIT(12);
  reg(SlcBase, 0x5c) = BIT(17) | BIT(16);
  reg(SlcBase, 0x24) =
      reinterpret_cast<uint32_t>(&dmaDescriptors[0]) & SlcRxlLinkAddressMask;
  ets_isr_attach(SlcInterruptNumber, slcIsr, nullptr);
  reg(SlcBase, 0x0c) = SlcInterruptMask;
  reg(SlcBase, 0x10) = 0xffffffff;
  ets_isr_unmask(1 << SlcInterruptNumber);

  const uint32_t muxValue =
      (((FUNC_I2SO_DATA & BIT(2)) << 2) | (FUNC_I2SO_DATA & 0x03))
      << PERIPHS_IO_MUX_FUNC_S;
  *reinterpret_cast<volatile uint32_t*>(PERIPHS_IO_MUX_U0RXD_U) =
      muxValue;
  rom_i2c_writeReg_Mask(0x67, 4, 4, 7, 0, 0x93);

  reg(I2sBase, 0x08) = I2sResetMask;
  reg(I2sBase, 0x08) = 0;
  reg(I2sBase, 0x20) = I2sDmaEnable;
  reg(I2sBase, 0x08) =
      I2sRightFirst | I2sMsbRight | I2sReceiveSlaveMode |
      I2sReceiveMsbShift | I2sTransmitMsbShift |
      ((bckDivider & I2sBckDivMask) << I2sBckDivShift) |
      ((clkmDivider & I2sClkmDivMask) << I2sClkmDivShift);
  reg(I2sBase, 0x14) = BIT(3) | BIT(0);
  reg(I2sBase, 0x18) = 0;
  reg(I2sBase, 0x08) |= I2sTxStart;
  reg(SlcBase, 0x24) =
      ((reinterpret_cast<uint32_t>(&dmaDescriptors[0]) &
        SlcRxlLinkAddressMask) |
       SlcRxlLinkStart);

  sampleRate_ = sampleRate;
  initialized_ = true;
  return true;
}

void I2sAudioHal::end() {
  if (!initialized_) {
    return;
  }

  noInterrupts();
  driverRunning = false;
  reg(SlcBase, 0x24) = SlcRxlLinkStop;
  reg(SlcBase, 0x0c) = 0;
  reg(SlcBase, 0x10) = 0xffffffff;
  ets_isr_mask(1 << SlcInterruptNumber);
  reg(I2sBase, 0x08) &= ~I2sTxStart;
  *reinterpret_cast<volatile uint32_t*>(PERIPHS_IO_MUX_U0RXD_U) =
      (FUNC_U0RXD << PERIPHS_IO_MUX_FUNC_S) | (1 << 7);
  interrupts();

  initialized_ = false;
  sampleRate_ = 0;
  upsampleFactor_ = 1;
  pendingRepeats_ = 0;
  pendingSample_ = false;
  pendingWord_ = 0;
}

size_t I2sAudioHal::pushSamples8Bit(const uint8_t* samples, size_t count) {
  if (!initialized_ || !samples || count == 0) {
    return 0;
  }

  size_t written = 0;
  while (pendingRepeats_ != 0) {
    if (!appendWord(pendingWord_)) {
      return written;
    }
    --pendingRepeats_;
  }
  if (pendingSample_) {
    ++written;
    pendingSample_ = false;
    pendingWord_ = 0;
  }

  while (written < count) {
    const uint32_t value = pwmSample(samples[written]);
    uint8_t repeats = upsampleFactor_;
    while (repeats != 0 && appendWord(value)) {
      --repeats;
    }
    if (repeats != 0) {
      if (repeats < upsampleFactor_) {
        pendingWord_ = value;
        pendingRepeats_ = repeats;
        pendingSample_ = true;
      }
      break;
    }
    ++written;
  }
  return written;
}

void I2sAudioHal::playSineTone(uint16_t freqHz, uint16_t durationMs) {
  if (!initialized_ || freqHz == 0 || durationMs == 0) {
    return;
  }

  static uint8_t samples[32];
  const uint32_t sampleCount =
      static_cast<uint32_t>(sampleRate_) * durationMs / 1000;
  uint32_t generated = 0;
  while (generated < sampleCount) {
    const uint8_t count = static_cast<uint8_t>(
        sampleCount - generated < sizeof(samples) ? sampleCount - generated
                                                   : sizeof(samples));
    for (uint8_t i = 0; i < count; ++i) {
      const float phase =
          6.28318530718f * freqHz * (generated + i) / sampleRate_;
      samples[i] = static_cast<uint8_t>(128.0f + 127.0f * sinf(phase));
    }

    size_t pushed = 0;
    while (pushed < count) {
      pushed += pushSamples8Bit(samples + pushed, count - pushed);
      if (pushed < count) {
        yield();
      }
    }
    generated += count;
  }
}

void I2sAudioHal::playSilence() {
  if (!initialized_) {
    return;
  }

  pendingRepeats_ = 0;
  pendingSample_ = false;
  pendingWord_ = 0;
  for (uint16_t generated = 0; generated < SamplesPerDmaBuffer * 2;) {
    if (appendWord(PdmSilence)) {
      ++generated;
    } else {
      yield();
    }
  }
}
