#include "sd_bench_hal.h"

#include <SdFat.h>
#include <SPI.h>

#include "board_pins.h"
#include "spi_bus.h"

namespace {
constexpr uint16_t ChunkBytes = 512;

uint8_t expectedByte(uint32_t offset) {
  return static_cast<uint8_t>((offset * 37U + 11U) & 0xFFU);
}

uint32_t updateCrc32(uint32_t crc, uint8_t value) {
  crc ^= value;
  for (uint8_t bit = 0; bit < 8; ++bit) {
    crc = (crc >> 1) ^ (0xEDB88320UL & (0U - (crc & 1U)));
  }
  return crc;
}

uint32_t waitCardReady(SdFs& sd, uint32_t timeoutMs = 1000UL) {
  const uint32_t t0 = millis();
  if (sd.card()) {
    sd.card()->syncDevice();
  }
  while (sd.card() && sd.card()->isBusy() && (millis() - t0 < timeoutMs)) {
    delay(1);
    yield();
  }
  return millis() - t0;
}

void recoverSdIdle() {
  pinMode(BoardPins::Vs23Cs, OUTPUT);
  pinMode(BoardPins::MicroSdCs, OUTPUT);
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  GPF(BoardPins::SpiMiso) |= (1U << GPFPU);

  SPI.beginTransaction(SPISettings(250000UL, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 16; ++i) {
    SPI.transfer(0xFF);
  }

  digitalWrite(BoardPins::MicroSdCs, LOW);
  delayMicroseconds(50);
  const uint8_t b0 = SPI.transfer(0xFF);
  const uint8_t b1 = SPI.transfer(0xFF);

  if (b0 != 0xFF || b1 != 0xFF) {
    // Abort any stuck multi-block read (CMD12).
    SPI.transfer(0x4C);
    SPI.transfer(0x00);
    SPI.transfer(0x00);
    SPI.transfer(0x00);
    SPI.transfer(0x00);
    SPI.transfer(0x61);
    SPI.transfer(0xFF); // stuff byte

    uint8_t after = 0x00;
    uint32_t t0 = millis();
    uint16_t count = 0;
    while (millis() - t0 < 250UL) {
      after = SPI.transfer(0xFF);
      if (after == 0xFF) {
        break;
      }
      if ((++count & 0x0FU) == 0) {
        yield();
      }
    }

    if (after != 0xFF) {
      // Abort any interrupted multi-block write (STOP_TRAN_TOKEN).
      SPI.transfer(0xFD);
      SPI.transfer(0xFF);
      t0 = millis();
      count = 0;
      while (millis() - t0 < 250UL) {
        after = SPI.transfer(0xFF);
        if (after == 0xFF) {
          break;
        }
        if ((++count & 0x0FU) == 0) {
          yield();
        }
      }
    }

    Serial.printf("[SD_RECOVER] b0=0x%02X b1=0x%02X after=0x%02X\n",
                  b0, b1, after);
  }

  digitalWrite(BoardPins::MicroSdCs, HIGH);
  for (uint8_t i = 0; i < 16; ++i) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
}

void logCmd0Diagnostic() {
  pinMode(BoardPins::Vs23Cs, OUTPUT);
  pinMode(BoardPins::MicroSdCs, OUTPUT);
  digitalWrite(BoardPins::Vs23Cs, HIGH);
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  GPF(BoardPins::SpiMiso) |= (1U << GPFPU);

  SPI.beginTransaction(SPISettings(250000UL, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 32; ++i) {
    SPI.transfer(0xFF);
  }
  const uint8_t idleMiso = SPI.transfer(0xFF);

  digitalWrite(BoardPins::MicroSdCs, LOW);
  delayMicroseconds(50);
  const uint8_t csLowMiso = SPI.transfer(0xFF);

  // Raw CMD0 (GO_IDLE_STATE)
  SPI.transfer(0x40);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x95);

  uint8_t resp[8];
  for (uint8_t i = 0; i < 8; ++i) {
    resp[i] = SPI.transfer(0xFF);
  }
  digitalWrite(BoardPins::MicroSdCs, HIGH);
  SPI.transfer(0xFF);
  SPI.endTransaction();

  Serial.printf(
      "[SD_DIAG] idle_miso=0x%02X cs_low_miso=0x%02X cmd0_resp=%02X %02X %02X %02X %02X %02X %02X %02X\n",
      idleMiso, csLowMiso, resp[0], resp[1], resp[2], resp[3], resp[4], resp[5],
      resp[6], resp[7]);
}
} // namespace

SdBenchResult SdBenchHal::runReadWriteTest(uint32_t totalBytes,
                                           const char* testPath) {
  SdBenchResult res = {false, false, 0, 0, 0, 0, 0, 0, 0};
  if (totalBytes == 0 || !testPath) {
    return res;
  }

  if (!SpiBus::acquireSdBus()) {
    res.errorCode = 0xFE; // SPI bus busy
    return res;
  }

  // Recover SD card if left in a busy/multi-block state and send >74 idle clocks.
  recoverSdIdle();

  SdFs sd;
  static const uint32_t clocksHz[] = {
      SD_SCK_MHZ(10), SD_SCK_MHZ(4), SD_SCK_MHZ(1), SD_SCK_HZ(400000)};
  static const uint8_t clocksLabel[] = {10, 4, 1, 0};
  bool mounted = false;
  for (uint8_t i = 0; i < sizeof(clocksHz) / sizeof(clocksHz[0]); ++i) {
    digitalWrite(BoardPins::Vs23Cs, HIGH);
    digitalWrite(BoardPins::MicroSdCs, HIGH);
    SdSpiConfig cfg(BoardPins::MicroSdCs, SHARED_SPI, clocksHz[i]);
    if (sd.begin(cfg)) {
      mounted = true;
      res.clockMhz = clocksLabel[i];
      break;
    }
    res.errorCode = sd.sdErrorCode();
    res.errorData = sd.sdErrorData();
    yield();
  }

  if (!mounted) {
    logCmd0Diagnostic();
    SpiBus::releaseSdBus();
    return res;
  }

  res.mounted = true;
  res.errorCode = 0;
  res.errorData = 0;
  const uint64_t sectors = sd.card()->sectorCount();
  res.capacityMb = static_cast<uint32_t>((sectors * 512ULL) / (1024ULL * 1024ULL));

  static uint8_t buf[ChunkBytes];
  uint32_t expectedCrc = 0xFFFFFFFFUL;
  uint32_t readCrc = 0xFFFFFFFFUL;
  bool writeOk = true;
  bool readOk = true;

  if (sd.exists(testPath)) {
    sd.remove(testPath);
  }

  FsFile f = sd.open(testPath, O_RDWR | O_CREAT | O_TRUNC);
  if (!f) {
    writeOk = false;
    res.errorCode = sd.sdErrorCode();
    res.errorData = sd.sdErrorData();
  } else {
    const uint32_t t0 = micros();
    uint32_t offset = 0;
    while (offset < totalBytes) {
      const uint16_t chunk = (totalBytes - offset > ChunkBytes)
                                 ? ChunkBytes
                                 : static_cast<uint16_t>(totalBytes - offset);
      for (uint16_t i = 0; i < chunk; ++i) {
        const uint8_t b = expectedByte(offset + i);
        buf[i] = b;
        expectedCrc = updateCrc32(expectedCrc, b);
      }
      if (f.write(buf, chunk) != chunk) {
        writeOk = false;
        break;
      }
      offset += chunk;
      yield();
    }
    f.flush();
    f.close();
    waitCardReady(sd, 1000UL);
    const uint32_t dt = micros() - t0;
    if (writeOk && dt > 0) {
      res.writeKbps = static_cast<uint32_t>(
          (static_cast<uint64_t>(totalBytes) * 1000000ULL) / (1024ULL * dt));
    }
  }

  if (writeOk) {
    f = sd.open(testPath, O_RDONLY);
    if (!f) {
      readOk = false;
    } else {
      const uint32_t t0 = micros();
      uint32_t offset = 0;
      while (offset < totalBytes) {
        const uint16_t chunk = (totalBytes - offset > ChunkBytes)
                                   ? ChunkBytes
                                   : static_cast<uint16_t>(totalBytes - offset);
        const int got = f.read(buf, chunk);
        if (got != chunk) {
          readOk = false;
          break;
        }
        for (uint16_t i = 0; i < chunk; ++i) {
          if (buf[i] != expectedByte(offset + i)) {
            readOk = false;
            break;
          }
          readCrc = updateCrc32(readCrc, buf[i]);
        }
        if (!readOk) {
          break;
        }
        offset += chunk;
        yield();
      }
      f.close();
      const uint32_t dt = micros() - t0;
      if (readOk && dt > 0) {
        res.readKbps = static_cast<uint32_t>(
            (static_cast<uint64_t>(totalBytes) * 1000000ULL) / (1024ULL * dt));
      }
    }
  }

  sd.remove(testPath);
  waitCardReady(sd, 1000UL);
  sd.end();
  SpiBus::releaseSdBus();

  expectedCrc ^= 0xFFFFFFFFUL;
  readCrc ^= 0xFFFFFFFFUL;
  res.crc32 = readCrc;
  res.passed = writeOk && readOk && (expectedCrc == readCrc);
  return res;
}
