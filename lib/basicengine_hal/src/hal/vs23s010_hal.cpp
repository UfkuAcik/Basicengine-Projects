#include "vs23s010_hal.h"

#include <SPI.h>

#include "spi_bus.h"

namespace {
constexpr uint8_t WriteMemory = 0x02;
constexpr uint8_t ReadMemory = 0x03;
constexpr uint8_t ReadDeviceId = 0x9f;
constexpr uint8_t WriteGpioControl = 0x82;
constexpr uint8_t ReadGpio = 0x86;
constexpr uint8_t WriteStatus = 0x01;
constexpr uint8_t ReadStatus = 0x05;
constexpr uint8_t WriteMultiIc = 0xb8;
constexpr uint16_t SequentialMode = 0x0040;
constexpr uint8_t Program = 0x30;
constexpr uint8_t PictureStart = 0x28;
constexpr uint8_t PictureEnd = 0x29;
constexpr uint8_t LineLength = 0x2a;
constexpr uint8_t IndexStart = 0x2c;
constexpr uint8_t VideoControl1 = 0x2b;
constexpr uint8_t VideoControl2 = 0x2d;
constexpr uint8_t CurrentLine = 0x53;
constexpr uint32_t MaxVideoSpiClockHz = 26666667UL;

constexpr uint16_t Vdctrl1PllEnable = 1U << 12;
constexpr uint16_t Vdctrl1SelectPllClock = 1U << 13;
constexpr uint16_t Vdctrl2LineCount = 1U << 0;
constexpr uint16_t Vdctrl2PixelWidth = 1U << 10;
constexpr uint16_t Vdctrl2Pal = 1U << 14;
constexpr uint16_t Vdctrl2EnableVideo = 1U << 15;

alignas(4) uint8_t spiStaging[64];
alignas(4) uint8_t clearChunk[64] = {};
alignas(4) uint8_t repeatedWords[64];
alignas(4) uint8_t mappedScanline[Vs23s010Hal::Width + 16];
alignas(4) uint8_t pictureIndexBurst[Vs23s010Hal::Height * 3];

void transferAddress(uint32_t address) {
  SPI.transfer(static_cast<uint8_t>(address >> 16));
  SPI.transfer(static_cast<uint8_t>(address >> 8));
  SPI.transfer(static_cast<uint8_t>(address));
}

uint16_t readDeviceId() {
  SPI.transfer(ReadDeviceId);
  const uint8_t high = SPI.transfer(0);
  const uint8_t low = SPI.transfer(0);
  return static_cast<uint16_t>((static_cast<uint16_t>(high) << 8) | low);
}

bool readStatus(uint8_t& status) {
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(ReadStatus);
  status = SPI.transfer(0);
  SpiBus::endVideoSpi();
  return true;
}

bool writeStatus(uint8_t status) {
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(WriteStatus);
  SPI.transfer(status);
  SpiBus::endVideoSpi();
  return true;
}

uint16_t rounded(double value) {
  return static_cast<uint16_t>(value + 0.5);
}
}

bool Vs23s010Hal::begin(bool palMode) {
  Serial.println(F("[VS23] begin: SPI"));
  SpiBus::begin();

  Serial.println(F("[VS23] stage: STATUS"));
  uint8_t status = 0;
  if (!readStatus(status)) {
    Serial.println(F("[VS23] STATUS read failed"));
    return false;
  }
  Serial.printf("[VS23] STATUS before=0x%02X\n", status);
  if (!writeStatus(static_cast<uint8_t>(SequentialMode))) {
    Serial.println(F("[VS23] STATUS write failed"));
    return false;
  }
  if (!readStatus(status)) {
    Serial.println(F("[VS23] STATUS verify read failed"));
    return false;
  }
  Serial.printf("[VS23] STATUS after=0x%02X\n", status);

  Serial.println(F("[VS23] stage: DEVID"));
  if (!SpiBus::beginVideoSpi()) {
    Serial.println(F("[VS23] DEVID read failed: SPI busy"));
    return false;
  }
  const uint16_t deviceId = readDeviceId();
  SpiBus::endVideoSpi();
  deviceId_ = deviceId;
  Serial.printf("[VS23] DEVID=0x%04X\n", deviceId);
#ifdef VS23_STRICT_DEVID
  if (deviceId != 0x2b00) {
    Serial.println(F("[VS23] unexpected device ID"));
    return false;
  }
#endif

  Serial.println(F("[VS23] stage: GPIO init"));
  if (!SpiBus::beginVideoSpi()) {
    Serial.println(F("[VS23] GPIO init failed: SPI busy"));
    return false;
  }
  gpioState_ = 0x0f;
  SPI.transfer(WriteGpioControl);
  SPI.transfer16(0x000f);
  SpiBus::endVideoSpi();

  Serial.println(palMode ? F("[VS23] stage: PAL init")
                         : F("[VS23] stage: NTSC init"));
  if (!initializeVideo(palMode)) {
    Serial.println(F("[VS23] video init failed"));
    return false;
  }

  for (uint16_t i = 0; i < 256; ++i) {
    // The pixel byte is already a native NTSC palette index.
    palette_[i] = static_cast<uint8_t>(i);
  }
  identityPalette_ = true;
  spiClockHz_ = 11000000UL;
  initialized_ = true;
  Serial.println(F("[VS23] PAL/NTSC init: complete"));
  return true;
}

bool Vs23s010Hal::setSpiClockHz(uint32_t hz) {
  if (!initialized_ || hz == 0 || hz > MaxVideoSpiClockHz) {
    return false;
  }
  spiClockHz_ = hz;
  SpiBus::setVideoClockHz(hz);
  return true;
}

bool Vs23s010Hal::writeVram(uint32_t address, uint8_t* data, uint32_t length) {
  if (!data || address >= VramSize || length > VramSize - address ||
      !SpiBus::beginVideoSpi()) {
    return false;
  }

  spiStaging[0] = WriteMemory;
  spiStaging[1] = static_cast<uint8_t>(address >> 16);
  spiStaging[2] = static_cast<uint8_t>(address >> 8);
  spiStaging[3] = static_cast<uint8_t>(address);
  SPI.writeBytes(spiStaging, 4);
  for (uint32_t offset = 0; offset < length;) {
    const uint32_t chunk = (length - offset < sizeof(spiStaging))
                               ? length - offset
                               : sizeof(spiStaging);
    memcpy(spiStaging, data + offset, chunk);
    SPI.writeBytes(spiStaging, chunk);
    offset += chunk;
  }
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::readVram(uint32_t address, uint8_t* data, uint32_t length) {
  if (!data || address >= VramSize || length > VramSize - address ||
      !SpiBus::beginVideoSpi()) {
    return false;
  }

  spiStaging[0] = ReadMemory;
  spiStaging[1] = static_cast<uint8_t>(address >> 16);
  spiStaging[2] = static_cast<uint8_t>(address >> 8);
  spiStaging[3] = static_cast<uint8_t>(address);
  SPI.writeBytes(spiStaging, 4);
  for (uint32_t offset = 0; offset < length;) {
    const uint32_t chunk = (length - offset < sizeof(spiStaging))
                               ? length - offset
                               : sizeof(spiStaging);
    memset(spiStaging, 0, chunk);
    SPI.transferBytes(nullptr, spiStaging, chunk);
    memcpy(data + offset, spiStaging, chunk);
    offset += chunk;
  }
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::writeVramByte(uint32_t address, uint8_t value) {
  if (address >= VramSize || !SpiBus::beginVideoSpi()) {
    return false;
  }
  spiStaging[0] = WriteMemory;
  spiStaging[1] = static_cast<uint8_t>(address >> 16);
  spiStaging[2] = static_cast<uint8_t>(address >> 8);
  spiStaging[3] = static_cast<uint8_t>(address);
  spiStaging[4] = value;
  SPI.writeBytes(spiStaging, 5);
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::readVramByte(uint32_t address, uint8_t& value) {
  if (address >= VramSize || !SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(ReadMemory);
  transferAddress(address);
  value = SPI.transfer(0);
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::writeRegister(uint8_t command, uint16_t value) {
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(command);
  SPI.transfer16(value);
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::writeByteRegister(uint8_t command, uint8_t value) {
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(command);
  SPI.transfer(value);
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::fillWords(uint32_t wordAddress, uint32_t wordCount,
                            uint16_t value) {
  for (uint16_t i = 0; i < sizeof(repeatedWords); i += 2) {
    repeatedWords[i] = static_cast<uint8_t>(value >> 8);
    repeatedWords[i + 1] = static_cast<uint8_t>(value);
  }

  uint32_t offset = 0;
  uint32_t remaining = wordCount * 2;
  while (remaining != 0) {
    const uint32_t chunk = remaining < sizeof(repeatedWords)
                               ? remaining
                               : sizeof(repeatedWords);
    if (!writeVram(wordAddress * 2 + offset, repeatedWords, chunk)) {
      return false;
    }
    offset += chunk;
    remaining -= chunk;
    if ((offset & 0x0fffU) == 0) {
      yield();
    }
  }
  return true;
}

bool Vs23s010Hal::writeLineIndex(uint16_t line, uint16_t wordAddress,
                                uint32_t indexStartBytes) {
  uint8_t index[3] = {0, static_cast<uint8_t>(wordAddress),
                      static_cast<uint8_t>(wordAddress >> 8)};
  return writeVram(indexStartBytes + static_cast<uint32_t>(line) * 3, index,
                   sizeof(index));
}

bool Vs23s010Hal::updatePictureIndexes(uint32_t bufferBase) {
  for (uint16_t y = 0; y < Height; ++y) {
    const uint32_t address = bufferBase + static_cast<uint32_t>(y) * lineStride_;
    const uint16_t offset = y * 3;
    pictureIndexBurst[offset] = static_cast<uint8_t>((address << 7) & 0x80);
    pictureIndexBurst[offset + 1] = static_cast<uint8_t>(address >> 1);
    pictureIndexBurst[offset + 2] = static_cast<uint8_t>(address >> 9);
  }
  const uint32_t indexAddress =
      indexStartBytes_ + static_cast<uint32_t>(firstPictureLine_) * 3;
  return writeVram(indexAddress, pictureIndexBurst, sizeof(pictureIndexBurst));
}

bool Vs23s010Hal::readCurrentLine(uint16_t& line) {
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(CurrentLine);
  line = static_cast<uint16_t>(
      (static_cast<uint16_t>(SPI.transfer(0)) << 8) | SPI.transfer(0));
  SpiBus::endVideoSpi();
  line &= 0x0fffU;
  return true;
}

bool Vs23s010Hal::waitForVerticalBlank() {
  const uint32_t startedAt = millis();
  while (millis() - startedAt < 50) {
    if (isInVBlank()) {
      return true;
    }
    yield();
  }
  return false;
}

bool Vs23s010Hal::initializeVideo(bool palMode) {
  const double crystalMHz = palMode ? 4.43361875 : 3.579545;
  const double lineLengthUs = palMode ? 64.0 : 63.5555;
  const double shortSyncUs = palMode ? 2.35 : 2.542;
  const double longSyncUs = palMode ? 27.3 : 27.33275;
  const double burstUs = palMode ? 5.6 : 5.3;
  const double burstDurationUs = palMode ? 2.25 : 2.67;
  const double blankEndUs = palMode ? 10.5 : 9.155;
  const double frontPorchUs = palMode ? 62.5 : 61.8105;
  const uint16_t totalLines = palMode ? 313 : 262;
  const uint16_t frontPorchLines = palMode ? 22 : 20;
  const uint16_t left = palMode ? 20 : 15;
  const uint16_t top = palMode ? 42 : 24;
  const uint16_t clocksPerPixel = palMode ? 6 : 5;
  const uint16_t extraBytes = palMode ? 8 : 9;
  const uint16_t pllClocksPerLine =
      static_cast<uint16_t>(lineLengthUs * crystalMHz * 8.0 + 0.5 - 10.0);
  const uint16_t colorClocksPerLine =
      static_cast<uint16_t>(lineLengthUs * crystalMHz + 0.5 - 10.0 / 8.0);
  const uint16_t colorClocksHalfLine =
      static_cast<uint16_t>(lineLengthUs * crystalMHz / 2.0 + 0.5 -
                            10.0 / 8.0);
  const uint16_t shortSync =
      static_cast<uint16_t>(shortSyncUs * crystalMHz - 10.0 / 8.0);
  const uint16_t shortSyncMiddle =
      static_cast<uint16_t>(shortSyncUs * crystalMHz);
  const uint16_t longSync = static_cast<uint16_t>(longSyncUs * crystalMHz);
  const uint16_t longSyncMiddle = longSync;
  const uint16_t sync =
      static_cast<uint16_t>(4.7 * crystalMHz - 10.0 / 8.0);
  const uint16_t burst =
      static_cast<uint16_t>(burstUs * crystalMHz - 10.0 / 8.0);
  const uint16_t burstDuration =
      static_cast<uint16_t>(burstDurationUs * crystalMHz);
  const uint16_t blankEnd =
      static_cast<uint16_t>(blankEndUs * crystalMHz - 10.0 / 8.0);
  const uint16_t frontPorch =
      static_cast<uint16_t>(frontPorchUs * crystalMHz - 10.0 / 8.0);
  const uint16_t startPixel = blankEnd + left;
  const uint16_t endPixel =
      startPixel + static_cast<uint16_t>(clocksPerPixel * Width / 8);
  const uint16_t pictureWidth =
      static_cast<uint16_t>((endPixel - startPixel) * 8 / clocksPerPixel);
  const uint16_t pictureStartLine = frontPorchLines + top;
  const uint16_t protolineLengthWords = rounded(lineLengthUs * crystalMHz);
  const uint16_t indexStartLongwords =
      static_cast<uint16_t>((protolineLengthWords * 4U + 1U) / 2U);
  const uint32_t indexStartBytes =
      static_cast<uint32_t>(indexStartLongwords) * 4U;
  const uint32_t pictureLineStart =
      indexStartBytes + static_cast<uint32_t>(totalLines) * 3U + 1U;
  const uint16_t pictureLineBytes = pictureWidth + 1;

  if (pictureWidth != Width ||
      pictureStartLine + static_cast<uint32_t>(Height) > totalLines) {
    return false;
  }

  rasterLines_ = totalLines;
  firstPictureLine_ = pictureStartLine;
  lineStride_ = pictureLineBytes + extraBytes;
  indexStartBytes_ = indexStartBytes;
  frontBuffer_ = pictureLineStart;
  backBuffer_ = frontBuffer_ + static_cast<uint32_t>(lineStride_) * Height;
  if (backBuffer_ + static_cast<uint32_t>(lineStride_) * Height > VramSize) {
    return false;
  }

  if (!writeRegister(VideoControl2, 0) ||
      !writeByteRegister(WriteMultiIc, 0x0e) ||
      !writeStatus(static_cast<uint8_t>(SequentialMode)) ||
      !writeRegister(PictureStart, startPixel - 1) ||
      !writeRegister(PictureEnd, endPixel - 1) ||
      !writeRegister(VideoControl1,
                     Vdctrl1PllEnable | Vdctrl1SelectPllClock)) {
    return false;
  }

  for (uint32_t address = 0; address < VramSize; address += sizeof(clearChunk)) {
    if (!writeVram(address, clearChunk, sizeof(clearChunk))) {
      return false;
    }
    if ((address & 0x0fffU) == 0) {
      yield();
    }
  }

  if (!writeRegister(LineLength, pllClocksPerLine) ||
      !writeRegister(IndexStart, indexStartLongwords)) {
    return false;
  }

  for (uint16_t line = 0; line < totalLines; ++line) {
    if (!writeLineIndex(line, 0, indexStartBytes)) {
      return false;
    }
    if ((line & 0x0fU) == 0) {
      yield();
    }
  }

  const uint32_t proto0 = 0;
  const uint32_t proto1 = protolineLengthWords;
  const uint32_t proto2 = protolineLengthWords * 2U;
  const uint32_t proto3 = protolineLengthWords * 3U;
  const uint32_t blankWords = colorClocksPerLine + 1U;
  if (!fillWords(proto0, blankWords, 0x0066) ||
      !fillWords(proto0 + blankEnd, frontPorch - blankEnd, 0x0066) ||
      !fillWords(proto0, sync, 0) ||
      !fillWords(proto1, blankWords, 0x0066) ||
      !fillWords(proto1, shortSync, 0) ||
      !fillWords(proto1 + colorClocksHalfLine, shortSyncMiddle, 0) ||
      !fillWords(proto2, blankWords, 0x0066) ||
      !fillWords(proto2, longSync, 0) ||
      !fillWords(proto2 + colorClocksHalfLine, longSyncMiddle, 0) ||
      !fillWords(proto3, blankWords, 0x0066) ||
      !fillWords(proto3, longSync, 0) ||
      !fillWords(proto3 + colorClocksHalfLine, shortSyncMiddle, 0)) {
    return false;
  }

  const uint8_t programOp0 = palMode ? 0x2a : 0x6a;
  const uint8_t programOp1 = palMode ? 0x6b : 0x2b;
  const uint8_t programOp2 = 0x93;
  const uint8_t programOp3 = 0xc0;
  const uint8_t burstVector = palMode ? 0xdd : 0x0c;
  if (!SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(Program);
  SPI.transfer(programOp3);
  SPI.transfer(programOp2);
  SPI.transfer(programOp1);
  SPI.transfer(programOp0);
  SpiBus::endVideoSpi();
  if (!fillWords(proto0 + burst, burstDuration,
                 static_cast<uint16_t>((burstVector << 8) | 0x66))) {
    return false;
  }

  if (palMode) {
    if (!writeLineIndex(0, protolineLengthWords * 2, indexStartBytes) ||
        !writeLineIndex(1, protolineLengthWords * 2, indexStartBytes) ||
        !writeLineIndex(2, protolineLengthWords * 3, indexStartBytes) ||
        !writeLineIndex(3, protolineLengthWords, indexStartBytes) ||
        !writeLineIndex(4, protolineLengthWords, indexStartBytes)) {
      return false;
    }
    for (uint16_t line = totalLines - 3; line < totalLines; ++line) {
      if (!writeLineIndex(line, protolineLengthWords, indexStartBytes)) {
        return false;
      }
    }
  } else {
    for (uint16_t line = 0; line < 3; ++line) {
      if (!writeLineIndex(line, protolineLengthWords, indexStartBytes)) {
        return false;
      }
    }
    for (uint16_t line = 3; line < 6; ++line) {
      if (!writeLineIndex(line, protolineLengthWords * 2, indexStartBytes)) {
        return false;
      }
    }
    for (uint16_t line = 6; line < 9; ++line) {
      if (!writeLineIndex(line, protolineLengthWords, indexStartBytes)) {
        return false;
      }
    }
  }

  if (!updatePictureIndexes(frontBuffer_)) {
    return false;
  }

  const uint16_t totalVideoLines = palMode ? 314 : 263;
  const uint16_t pixelClockDivisor = clocksPerPixel - 1;
  const uint16_t videoControl2 =
      static_cast<uint16_t>((Vdctrl2LineCount * totalVideoLines) |
                            (Vdctrl2PixelWidth * pixelClockDivisor) |
                            (palMode ? Vdctrl2Pal : 0) |
                            Vdctrl2EnableVideo);
  return writeRegister(VideoControl2, videoControl2);
}

bool Vs23s010Hal::testVramPattern() {
  alignas(4) static uint8_t pattern[2] = {0xaa, 0x55};
  alignas(4) static uint8_t singleRead[2];
  alignas(4) static uint8_t burstRead[2];
  constexpr uint32_t TestAddress = 0x01ff00;

  uint8_t status = 0;
  Serial.println(F("[VS23] stage: VRAM status"));
  if (!readStatus(status)) {
    Serial.println(F("[VS23] STATUS before test: read failed"));
    return false;
  }
  Serial.printf("[VS23] STATUS before test=0x%02X\n", status);
  if (!writeStatus(static_cast<uint8_t>(SequentialMode)) ||
      !readStatus(status)) {
    Serial.println(F("[VS23] STATUS before test: write/read failed"));
    return false;
  }
  Serial.printf("[VS23] STATUS after test=0x%02X\n", status);

  Serial.println(F("[VS23] stage: VRAM single-byte writes"));
  if (!writeVramByte(TestAddress, pattern[0]) ||
      !writeVramByte(TestAddress + 1, pattern[1])) {
    Serial.println(F("[VS23] VRAM single-byte write failed"));
    return false;
  }
  Serial.printf("[VS23] VRAM single write: @0x%06lX=0x%02X, @0x%06lX=0x%02X\n",
                static_cast<unsigned long>(TestAddress), pattern[0],
                static_cast<unsigned long>(TestAddress + 1), pattern[1]);

  Serial.println(F("[VS23] stage: VRAM single-byte reads"));
  if (!readVramByte(TestAddress, singleRead[0]) ||
      !readVramByte(TestAddress + 1, singleRead[1])) {
    Serial.println(F("[VS23] VRAM single-byte read failed"));
    return false;
  }
  Serial.printf("[VS23] VRAM single read: @0x%06lX=0x%02X, @0x%06lX=0x%02X\n",
                static_cast<unsigned long>(TestAddress), singleRead[0],
                static_cast<unsigned long>(TestAddress + 1), singleRead[1]);

  Serial.println(F("[VS23] stage: VRAM burst write"));
  if (!writeVram(TestAddress, pattern, sizeof(pattern))) {
    Serial.println(F("[VS23] VRAM burst write failed"));
    return false;
  }
  Serial.printf("[VS23] VRAM burst write: @0x%06lX=0x%02X, @0x%06lX=0x%02X\n",
                static_cast<unsigned long>(TestAddress), pattern[0],
                static_cast<unsigned long>(TestAddress + 1), pattern[1]);

  if (!readVramByte(TestAddress, singleRead[0]) ||
      !readVramByte(TestAddress + 1, singleRead[1])) {
    Serial.println(F("[VS23] VRAM single-byte read after burst failed"));
    return false;
  }
  Serial.printf(
      "[VS23] VRAM single read after burst: @0x%06lX=0x%02X, @0x%06lX=0x%02X\n",
      static_cast<unsigned long>(TestAddress), singleRead[0],
      static_cast<unsigned long>(TestAddress + 1), singleRead[1]);

  Serial.println(F("[VS23] stage: VRAM burst read"));
  if (!readVram(TestAddress, burstRead, sizeof(burstRead))) {
    Serial.println(F("[VS23] VRAM burst read failed"));
    return false;
  }
  Serial.printf("[VS23] VRAM burst read: 0x%02X 0x%02X\n",
                burstRead[0], burstRead[1]);

  const bool passed = singleRead[0] == pattern[0] &&
                      singleRead[1] == pattern[1] &&
                      burstRead[0] == pattern[0] &&
                      burstRead[1] == pattern[1];
  Serial.println(passed ? F("[VS23] VRAM pattern: PASS")
                        : F("[VS23] VRAM pattern: FAIL"));
  return passed;
}

bool Vs23s010Hal::testVramBlock(uint32_t address, uint16_t length) {
  if (!initialized_ || length == 0 || address >= VramSize ||
      static_cast<uint32_t>(length) > VramSize - address) {
    return false;
  }
  constexpr uint16_t ChunkSize = 64;
  uint8_t tx[ChunkSize];
  uint8_t rx[ChunkSize];

  uint32_t offset = 0;
  while (offset < length) {
    const uint16_t chunk =
        (length - offset > ChunkSize) ? ChunkSize : static_cast<uint16_t>(length - offset);
    for (uint16_t i = 0; i < chunk; ++i) {
      tx[i] = static_cast<uint8_t>(((offset + i) * 73U + 0x5AU) ^ ((offset + i) >> 3));
    }
    if (!writeVram(address + offset, tx, chunk)) {
      return false;
    }
    offset += chunk;
  }

  offset = 0;
  while (offset < length) {
    const uint16_t chunk =
        (length - offset > ChunkSize) ? ChunkSize : static_cast<uint16_t>(length - offset);
    if (!readVram(address + offset, rx, chunk)) {
      return false;
    }
    for (uint16_t i = 0; i < chunk; ++i) {
      const uint8_t expected =
          static_cast<uint8_t>(((offset + i) * 73U + 0x5AU) ^ ((offset + i) >> 3));
      if (rx[i] != expected) {
        return false;
      }
    }
    offset += chunk;
  }
  return true;
}

void Vs23s010Hal::setPalette256(const uint8_t* palette) {
  if (!palette) {
    return;
  }
  memcpy(palette_, palette, sizeof(palette_));
  identityPalette_ = true;
  for (uint16_t i = 0; i < 256; ++i) {
    if (palette_[i] != static_cast<uint8_t>(i)) {
      identityPalette_ = false;
      break;
    }
  }
}

bool Vs23s010Hal::writeScanlineAt(uint32_t bufferBase, uint16_t y,
                                  const uint8_t* pixels, uint16_t len) {
  if (!initialized_ || !pixels || y >= Height || len == 0 || len > Width) {
    return false;
  }

  if (identityPalette_) {
    return writeVram(bufferBase + static_cast<uint32_t>(y) * lineStride_,
                     const_cast<uint8_t*>(pixels), len);
  }

  static uint8_t mapped[Width];
  for (uint16_t x = 0; x < len; ++x) {
    mapped[x] = palette_[pixels[x]];
  }
  return writeVram(bufferBase + static_cast<uint32_t>(y) * lineStride_, mapped,
                   len);
}

void Vs23s010Hal::writeScanline(uint16_t y, const uint8_t* pixels, uint16_t len) {
  writeScanlineAt(backBuffer_, y, pixels, len);
}

bool Vs23s010Hal::writeScanlineBoth(uint16_t y, const uint8_t* pixels,
                                    uint16_t len) {
  if (!writeScanlineAt(frontBuffer_, y, pixels, len)) {
    return false;
  }
  return writeScanlineAt(backBuffer_, y, pixels, len);
}

bool Vs23s010Hal::writeScanlineBlock(uint16_t startY, uint8_t rowCount,
                                     const uint8_t* pixels) {
  if (!initialized_ || !pixels || rowCount == 0 || startY >= Height ||
      rowCount > Height - startY || lineStride_ < Width ||
      static_cast<uint32_t>(lineStride_ - Width) > sizeof(clearChunk) ||
      !SpiBus::beginVideoSpi()) {
    return false;
  }

  const uint32_t startAddress =
      backBuffer_ + static_cast<uint32_t>(startY) * lineStride_;
  spiStaging[0] = WriteMemory;
  spiStaging[1] = static_cast<uint8_t>(startAddress >> 16);
  spiStaging[2] = static_cast<uint8_t>(startAddress >> 8);
  spiStaging[3] = static_cast<uint8_t>(startAddress);
  SPI.writeBytes(spiStaging, 4);

  if (identityPalette_) {
    for (uint8_t row = 0; row < rowCount; ++row) {
      const uint8_t* source = pixels + static_cast<uint16_t>(row) * Width;
      SPI.writeBytes(const_cast<uint8_t*>(source), Width);
      if (lineStride_ > Width) {
        SPI.writeBytes(clearChunk, lineStride_ - Width);
      }
    }
  } else {
    for (uint8_t row = 0; row < rowCount; ++row) {
      const uint8_t* source = pixels + static_cast<uint16_t>(row) * Width;
      for (uint16_t x = 0; x < Width; ++x) {
        mappedScanline[x] = palette_[source[x]];
      }
      memset(mappedScanline + Width, 0, lineStride_ - Width);
      SPI.writeBytes(mappedScanline, lineStride_);
    }
  }

  SpiBus::endVideoSpi();
  return true;
}

void Vs23s010Hal::fillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                           uint8_t color) {
  if (!initialized_ || x >= Width || y >= Height || w == 0 || h == 0) {
    return;
  }
  if (w > Width - x) {
    w = Width - x;
  }
  if (h > Height - y) {
    h = Height - y;
  }

  static uint8_t row[Width];
  memset(row, palette_[color], w);
  for (uint16_t line = y; line < y + h; ++line) {
    writeVram(backBuffer_ + static_cast<uint32_t>(line) * lineStride_ + x, row,
              w);
    if ((line & 0x0fU) == 0) {
      yield();
    }
  }
}

void Vs23s010Hal::drawColorBars() {
  // Nearest NTSC palette entries for SMPTE white, yellow, cyan, green,
  // magenta, red, blue, and black.
  static const uint8_t colors[] = {
      0xff, 0x87, 0x1d, 0x9c, 0x63, 0xe2, 0x78, 0x00};
  const uint16_t barWidth = Width / (sizeof(colors) / sizeof(colors[0]));
  for (uint16_t i = 0; i < sizeof(colors) / sizeof(colors[0]); ++i) {
    fillRect(i * barWidth, 0, barWidth, Height, colors[i]);
  }
}

void Vs23s010Hal::drawCalibrationGrid() {
  if (!initialized_) {
    return;
  }
  fillRect(0, 0, Width, Height, 0x00);
  for (uint16_t x = 0; x < Width; x += 32) {
    fillRect(x, 0, 1, Height, 0x05);
  }
  for (uint16_t y = 0; y < Height; y += 24) {
    fillRect(0, y, Width, 1, 0x05);
  }
  // Outer overscan border
  fillRect(0, 0, Width, 2, 0xff);
  fillRect(0, Height - 2, Width, 2, 0xff);
  fillRect(0, 0, 2, Height, 0xff);
  fillRect(Width - 2, 0, 2, Height, 0xff);
  // Inner safe-title border
  fillRect(16, 12, Width - 32, 1, 0x87);
  fillRect(16, Height - 13, Width - 32, 1, 0x87);
  fillRect(16, 12, 1, Height - 24, 0x87);
  fillRect(Width - 17, 12, 1, Height - 24, 0x87);
  // Center crosshair
  fillRect(Width / 2 - 1, Height / 2 - 12, 2, 24, 0x9c);
  fillRect(Width / 2 - 12, Height / 2 - 1, 24, 2, 0x9c);
  // Bottom color swatch bar
  static const uint8_t swatch[] = {0xff, 0x87, 0x1d, 0x9c, 0x63, 0xe2, 0x78, 0x03};
  for (uint16_t i = 0; i < 8; ++i) {
    fillRect(32 + i * 24, Height - 32, 22, 12, swatch[i]);
  }
}

bool Vs23s010Hal::setGpioMode(uint8_t pin, bool output) {
  if (!initialized_ || pin > 3) {
    return false;
  }
  const uint8_t bit = static_cast<uint8_t>(1U << (pin + 4));
  if (output) {
    gpioState_ |= bit;
  } else {
    gpioState_ &= static_cast<uint8_t>(~bit);
  }
  return writeByteRegister(WriteGpioControl, gpioState_);
}

bool Vs23s010Hal::writeGpio(uint8_t pin, bool high) {
  if (!initialized_ || pin > 3) {
    return false;
  }
  const uint8_t bit = static_cast<uint8_t>(1U << pin);
  if (high) {
    gpioState_ |= bit;
  } else {
    gpioState_ &= static_cast<uint8_t>(~bit);
  }
  return writeByteRegister(WriteGpioControl, gpioState_);
}

bool Vs23s010Hal::readGpioRaw(uint8_t& bits) {
  if (!initialized_ || !SpiBus::beginVideoSpi()) {
    return false;
  }
  SPI.transfer(ReadGpio);
  bits = SPI.transfer(0);
  SpiBus::endVideoSpi();
  return true;
}

bool Vs23s010Hal::readGpio(uint8_t pin) {
  if (pin > 3) {
    return false;
  }
  uint8_t bits = 0;
  if (!readGpioRaw(bits)) {
    return false;
  }
  return (bits & (1U << (pin + 4))) != 0;
}

bool Vs23s010Hal::isInVBlank() {
  if (!initialized_) {
    return false;
  }
  uint16_t line = 0;
  if (!readCurrentLine(line)) {
    return false;
  }
  const uint16_t pictureEndLine = firstPictureLine_ + Height;
  return line < firstPictureLine_ || line >= pictureEndLine;
}

void Vs23s010Hal::swapBuffersNow() {
  if (!initialized_) {
    return;
  }
  const uint32_t oldFront = frontBuffer_;
  if (!updatePictureIndexes(backBuffer_)) {
    Serial.println(F("[VS23] Line Index Table burst update failed"));
    return;
  }
  frontBuffer_ = backBuffer_;
  backBuffer_ = oldFront;
}

void Vs23s010Hal::swapBuffers() {
  if (!initialized_) {
    return;
  }
  if (!waitForVerticalBlank()) {
    Serial.println(F("[VS23] timed out waiting for vertical blank"));
    return;
  }
  swapBuffersNow();
}
