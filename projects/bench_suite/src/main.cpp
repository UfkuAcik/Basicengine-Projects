#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "hal/board_pins.h"
#include "hal/i2s_audio_hal.h"
#include "hal/ota_hal.h"
#include "hal/pcf8575_hal.h"
#include "hal/ps2_hal.h"
#include "hal/psx_hal.h"
#include "hal/sd_bench_hal.h"
#include "hal/tiny_font.h"
#include "hal/vs23s010_hal.h"

// Global instance required by hal/tiny_font.h
Vs23s010Hal video;

namespace {
constexpr uint8_t ColorBlack = 0x00;
constexpr uint8_t ColorWhite = 0xFF;
constexpr uint8_t ColorGray = 0x05;
constexpr uint8_t ColorYellow = 0x87;
constexpr uint8_t ColorCyan = 0x1D;
constexpr uint8_t ColorGreen = 0x9C;
constexpr uint8_t ColorRed = 0xE2;
constexpr uint8_t ColorBlue = 0x78;
constexpr uint32_t SafeVramTestAddr = 0x01F800UL;
constexpr uint16_t SafeVramTestLen = 1024;
constexpr uint32_t FullFrameBytes =
    static_cast<uint32_t>(Vs23s010Hal::Width) * Vs23s010Hal::Height;

struct SpiSweepEntry {
  uint32_t clockHz;
  const char* label;
  bool vramPass;
  uint32_t scanlineMsTenths;
  uint32_t scanlineFpsTenths;
  uint32_t scanlineKbps;
  uint32_t blockMsTenths;
  uint32_t blockFpsTenths;
  uint32_t blockKbps;
};

enum class ViewMode : uint8_t {
  Scoreboard,
  SpiSweep,
  Mandelbrot,
  PeripheralMonitor,
  CalibrationGrid
};

I2sAudioHal audio;
Ps2Hal keyboard;
Pcf8575Hal ioExpander;
PsxHal psx;
SdBenchHal sdBench;

bool videoReady = false;
bool audioReady = false;
bool i2cFound = false;
bool psxReady = false;
uint32_t bestSpiClockHz = 11000000UL;
const char* bestSpiLabel = "11.0";

// Benchmark results
uint32_t freeHeapBytes = 0;
uint32_t maxBlockBytes = 0;
uint8_t fragPct = 0;
uint32_t intMopsTenths = 0;
uint32_t crcKbps = 0;
uint32_t crcResult = 0;
uint32_t mandelbrotMs = 0;
uint16_t pcfInitialState = 0;
uint32_t i2c100kRps = 0;
uint32_t i2c400kRps = 0;
SdBenchResult sdResult = {false, false, 0, 0, 0, 0, 0, 0, 0};
PsxState lastPsx = {false, 0, 0, 128, 128, 128, 128};
uint8_t lastScancode = 0;
char lastAscii = 0;
uint32_t lastMonitorTick = 0;
ViewMode activeView = ViewMode::Scoreboard;

SpiSweepEntry spiSweep[] = {
    {11000000UL, "11.0", false, 0, 0, 0, 0, 0, 0},
    {14000000UL, "14.0", false, 0, 0, 0, 0, 0, 0},
    {18000000UL, "18.0", false, 0, 0, 0, 0, 0, 0},
    {20000000UL, "20.0", false, 0, 0, 0, 0, 0, 0},
    {26666667UL, "26.6", false, 0, 0, 0, 0, 0, 0},
};
constexpr size_t SpiSweepCount = sizeof(spiSweep) / sizeof(spiSweep[0]);

alignas(4) uint8_t lineBuf[Vs23s010Hal::Width];
alignas(4) uint8_t blockBuf[Vs23s010Hal::Width * 16]; // 16 rows = 4 KB

void drawHeader(const char* title) {
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  video.fillRect(0, 0, Vs23s010Hal::Width, 14, ColorBlue);
  drawText(4, 3, title, ColorWhite, ColorBlue);
}

void drawFooter(const char* hint) {
  video.fillRect(0, Vs23s010Hal::Height - 12, Vs23s010Hal::Width, 12, 0x01);
  drawText(4, Vs23s010Hal::Height - 10, hint, ColorGray, 0x01);
}

void runSystemStats() {
  freeHeapBytes = ESP.getFreeHeap();
  maxBlockBytes = ESP.getMaxFreeBlockSize();
  fragPct = ESP.getHeapFragmentation();
  Serial.printf("[BENCH] SYS cpu=%uMHz flash=%uKB free_heap=%lu max_blk=%lu frag=%u%%\n",
                static_cast<unsigned>(ESP.getCpuFreqMHz()),
                static_cast<unsigned>(ESP.getFlashChipSize() / 1024U),
                static_cast<unsigned long>(freeHeapBytes),
                static_cast<unsigned long>(maxBlockBytes),
                static_cast<unsigned>(fragPct));
}

void runCpuBench() {
  // 1. Integer arithmetic mix (5 ops/iter * 200,000 iters = 1,000,000 ops)
  constexpr uint32_t Iterations = 200000UL;
  volatile uint32_t sink = 0;
  uint32_t a = 0x12345678UL;
  uint32_t b = 0x9E3779B9UL;
  const uint32_t t0 = micros();
  for (uint32_t i = 0; i < Iterations; ++i) {
    a = (a + b) ^ (a >> 3);
    b = b + 0x7F4A7C15UL + i;
    a *= 0x27D4EB2DU;
    if ((i & 0x7FFFU) == 0) {
      yield();
    }
  }
  const uint32_t dtInt = micros() - t0;
  sink = a ^ b;
  (void)sink;
  // Report tenths of MOPS (1.0M ops * 10 = 10,000,000 / dt_us)
  intMopsTenths = (dtInt > 0) ? (10000000UL / dtInt) : 0;
  Serial.printf("[BENCH] CPU_INT time_us=%lu mops=%lu.%lu\n",
                static_cast<unsigned long>(dtInt),
                static_cast<unsigned long>(intMopsTenths / 10),
                static_cast<unsigned long>(intMopsTenths % 10));

  // 2. 64 KB CRC32 throughput
  static uint8_t crcBuf[256];
  for (uint16_t i = 0; i < sizeof(crcBuf); ++i) {
    crcBuf[i] = static_cast<uint8_t>((i * 53U + 7U) & 0xFFU);
  }
  uint32_t crc = 0xFFFFFFFFUL;
  const uint32_t tCrc0 = micros();
  for (uint16_t blk = 0; blk < 256; ++blk) {
    for (uint16_t i = 0; i < sizeof(crcBuf); ++i) {
      crc ^= crcBuf[i];
      for (uint8_t bit = 0; bit < 8; ++bit) {
        crc = (crc >> 1) ^ (0xEDB88320UL & (0U - (crc & 1U)));
      }
    }
    if ((blk & 0x1FU) == 0) {
      yield();
    }
  }
  const uint32_t dtCrc = micros() - tCrc0;
  crcResult = crc ^ 0xFFFFFFFFUL;
  crcKbps = (dtCrc > 0)
                ? static_cast<uint32_t>((65536ULL * 1000000ULL) / (1024ULL * dtCrc))
                : 0;
  Serial.printf("[BENCH] CPU_CRC32 bytes=65536 time_us=%lu KB/s=%lu crc=0x%08lX\n",
                static_cast<unsigned long>(dtCrc),
                static_cast<unsigned long>(crcKbps),
                static_cast<unsigned long>(crcResult));
}

void renderMandelbrot(bool showBanner) {
  if (!videoReady) {
    return;
  }
  // 256x192 rendered at 2x2 pixel blocks -> 128x96 fixed-point Mandelbrot
  constexpr uint16_t GridW = 128;
  constexpr uint16_t GridH = 96;
  constexpr uint8_t MaxIter = 24;
  constexpr int32_t Scale = 1024;
  constexpr int32_t XMin = -2250; // -2.20
  constexpr int32_t XMax = 920;   //  0.90
  constexpr int32_t YMin = -1200; // -1.17
  constexpr int32_t YMax = 1200;  //  1.17
  static const uint8_t PaletteRamp[16] = {
      0x78, 0x79, 0x1C, 0x1D, 0x1E, 0x9C, 0x9D, 0x87,
      0x88, 0xE2, 0xE3, 0x63, 0x64, 0xFF, 0x05, 0x00};

  const uint32_t t0 = millis();
  for (uint16_t gy = 0; gy < GridH; ++gy) {
    const int32_t ci = YMin + ((YMax - YMin) * static_cast<int32_t>(gy)) / (GridH - 1);
    for (uint16_t gx = 0; gx < GridW; ++gx) {
      const int32_t cr = XMin + ((XMax - XMin) * static_cast<int32_t>(gx)) / (GridW - 1);
      int32_t zr = 0;
      int32_t zi = 0;
      uint8_t iter = 0;
      while (iter < MaxIter) {
        const int32_t zr2 = (zr * zr) / Scale;
        const int32_t zi2 = (zi * zi) / Scale;
        if (zr2 + zi2 > 4 * Scale) {
          break;
        }
        const int32_t nextZi = (2 * zr * zi) / Scale + ci;
        zr = zr2 - zi2 + cr;
        zi = nextZi;
        ++iter;
      }
      const uint8_t color = (iter >= MaxIter) ? ColorBlack : PaletteRamp[iter & 0x0F];
      lineBuf[gx * 2] = color;
      lineBuf[gx * 2 + 1] = color;
    }
    video.writeScanline(gy * 2, lineBuf, Vs23s010Hal::Width);
    video.writeScanline(gy * 2 + 1, lineBuf, Vs23s010Hal::Width);
    if ((gy & 0x07U) == 0) {
      yield();
    }
  }
  mandelbrotMs = millis() - t0;
  if (showBanner) {
    char msg[36];
    snprintf(msg, sizeof(msg), "MANDEL 128X96 %lums",
             static_cast<unsigned long>(mandelbrotMs));
    drawText(4, 4, msg, ColorWhite, ColorBlack);
  }
  video.swapBuffers();
  Serial.printf("[BENCH] CPU_MANDEL grid=128x96 iter=%u time_ms=%lu\n",
                static_cast<unsigned>(MaxIter),
                static_cast<unsigned long>(mandelbrotMs));
}

void runSpiSweep() {
  if (!videoReady) {
    return;
  }
  for (uint16_t i = 0; i < Vs23s010Hal::Width; ++i) {
    lineBuf[i] = static_cast<uint8_t>(i);
  }
  for (uint16_t row = 0; row < 16; ++row) {
    memcpy(blockBuf + row * Vs23s010Hal::Width, lineBuf, Vs23s010Hal::Width);
  }

  bestSpiClockHz = 11000000UL;
  bestSpiLabel = "11.0";

  for (size_t i = 0; i < SpiSweepCount; ++i) {
    SpiSweepEntry& e = spiSweep[i];
    if (!video.setSpiClockHz(e.clockHz)) {
      e.vramPass = false;
      Serial.printf("[BENCH] SPI %sMHz setClock FAIL\n", e.label);
      continue;
    }

    e.vramPass = video.testVramBlock(SafeVramTestAddr, SafeVramTestLen);
    yield();

    // Measure full-frame per-scanline write (192 x 256 B)
    const uint32_t tLine0 = micros();
    for (uint16_t y = 0; y < Vs23s010Hal::Height; ++y) {
      video.writeScanline(y, lineBuf, Vs23s010Hal::Width);
    }
    const uint32_t dtLine = micros() - tLine0;
    e.scanlineMsTenths = dtLine / 100UL;
    e.scanlineFpsTenths = (dtLine > 0) ? (10000000UL / dtLine) : 0;
    e.scanlineKbps = (dtLine > 0)
                         ? static_cast<uint32_t>((static_cast<uint64_t>(FullFrameBytes) * 1000000ULL) /
                                                 (1024ULL * dtLine))
                         : 0;
    yield();

    // Measure full-frame 16-row burst block write (12 x 4 KB)
    const uint32_t tBlk0 = micros();
    for (uint16_t y = 0; y < Vs23s010Hal::Height; y += 16) {
      video.writeScanlineBlock(y, 16, blockBuf);
    }
    const uint32_t dtBlk = micros() - tBlk0;
    e.blockMsTenths = dtBlk / 100UL;
    e.blockFpsTenths = (dtBlk > 0) ? (10000000UL / dtBlk) : 0;
    e.blockKbps = (dtBlk > 0)
                      ? static_cast<uint32_t>((static_cast<uint64_t>(FullFrameBytes) * 1000000ULL) /
                                              (1024ULL * dtBlk))
                      : 0;
    yield();

    if (e.vramPass) {
      bestSpiClockHz = e.clockHz;
      bestSpiLabel = e.label;
    }

    Serial.printf(
        "[BENCH] SPI %sMHz vram=%s line=%lu.%lums(%lu.%luFPS,%luKB/s) blk=%lu.%lums(%lu.%luFPS,%luKB/s)\n",
        e.label, e.vramPass ? "PASS" : "FAIL",
        static_cast<unsigned long>(e.scanlineMsTenths / 10),
        static_cast<unsigned long>(e.scanlineMsTenths % 10),
        static_cast<unsigned long>(e.scanlineFpsTenths / 10),
        static_cast<unsigned long>(e.scanlineFpsTenths % 10),
        static_cast<unsigned long>(e.scanlineKbps),
        static_cast<unsigned long>(e.blockMsTenths / 10),
        static_cast<unsigned long>(e.blockMsTenths % 10),
        static_cast<unsigned long>(e.blockFpsTenths / 10),
        static_cast<unsigned long>(e.blockFpsTenths % 10),
        static_cast<unsigned long>(e.blockKbps));
  }

  video.setSpiClockHz(bestSpiClockHz);
  Serial.printf("[BENCH] SPI_BEST %sMHz\n", bestSpiLabel);
}

void runSdBench() {
  sdResult = sdBench.runReadWriteTest(65536UL);
  if (!sdResult.mounted) {
    Serial.printf("[BENCH] SD NO_CARD err=0x%02X data=0x%02X\n",
                  static_cast<unsigned>(sdResult.errorCode),
                  static_cast<unsigned>(sdResult.errorData));
  } else {
    Serial.printf("[BENCH] SD clk=%uMHz size=%luMB write=%luKB/s read=%luKB/s crc=0x%08lX result=%s\n",
                  static_cast<unsigned>(sdResult.clockMhz),
                  static_cast<unsigned long>(sdResult.capacityMb),
                  static_cast<unsigned long>(sdResult.writeKbps),
                  static_cast<unsigned long>(sdResult.readKbps),
                  static_cast<unsigned long>(sdResult.crc32),
                  sdResult.passed ? "PASS" : "FAIL");
  }
}

void runI2cBench() {
  i2cFound = ioExpander.begin(100000UL);
  if (!i2cFound) {
    Serial.println(F("[BENCH] PCF8575 NOT_FOUND addr=0x20"));
    return;
  }
  ioExpander.read16(pcfInitialState);

  constexpr uint16_t Reads = 100;
  uint16_t tmp = 0;

  ioExpander.setClockHz(100000UL);
  const uint32_t t100 = micros();
  uint16_t ok100 = 0;
  for (uint16_t i = 0; i < Reads; ++i) {
    if (ioExpander.read16(tmp)) {
      ++ok100;
    }
    if ((i & 0x1FU) == 0) {
      yield();
    }
  }
  const uint32_t dt100 = micros() - t100;
  i2c100kRps = (dt100 > 0)
                   ? static_cast<uint32_t>((static_cast<uint64_t>(ok100) * 1000000ULL) / dt100)
                   : 0;

  ioExpander.setClockHz(400000UL);
  const uint32_t t400 = micros();
  uint16_t ok400 = 0;
  for (uint16_t i = 0; i < Reads; ++i) {
    if (ioExpander.read16(tmp)) {
      ++ok400;
    }
    if ((i & 0x1FU) == 0) {
      yield();
    }
  }
  const uint32_t dt400 = micros() - t400;
  i2c400kRps = (dt400 > 0)
                   ? static_cast<uint32_t>((static_cast<uint64_t>(ok400) * 1000000ULL) / dt400)
                   : 0;
  ioExpander.setClockHz(100000UL);

  Serial.printf("[BENCH] PCF8575 addr=0x20 state=0x%04X r100k=%lu/s r400k=%lu/s\n",
                static_cast<unsigned>(pcfInitialState),
                static_cast<unsigned long>(i2c100kRps),
                static_cast<unsigned long>(i2c400kRps));
}

void runPsxCheck() {
  psxReady = psx.begin(video);
  if (psxReady) {
    psx.poll(lastPsx);
  }
  Serial.printf("[BENCH] PSX init=%s pad=%s type=0x%02X btn=0x%04X\n",
                psxReady ? "OK" : "FAIL",
                lastPsx.connected ? "CONNECTED" : "NO_PAD",
                static_cast<unsigned>(lastPsx.deviceType),
                static_cast<unsigned>(lastPsx.buttons));
}

void showScoreboard() {
  if (!videoReady) {
    return;
  }
  activeView = ViewMode::Scoreboard;
  drawHeader("ESP-12F BENCHMARK SUITE");
  char line[42];

  snprintf(line, sizeof(line), "CPU 160MHZ  HEAP:%luKB",
           static_cast<unsigned long>(freeHeapBytes / 1024UL));
  drawText(6, 22, line, ColorCyan, ColorBlack);

  snprintf(line, sizeof(line), "INT:%lu.%lu MOPS  CRC:%luKB/S",
           static_cast<unsigned long>(intMopsTenths / 10),
           static_cast<unsigned long>(intMopsTenths % 10),
           static_cast<unsigned long>(crcKbps));
  drawText(6, 36, line, ColorWhite, ColorBlack);

  snprintf(line, sizeof(line), "MANDEL 128X96: %lums",
           static_cast<unsigned long>(mandelbrotMs));
  drawText(6, 50, line, ColorWhite, ColorBlack);

  snprintf(line, sizeof(line), "SPI BEST: %sMHZ", bestSpiLabel);
  drawText(6, 68, line, ColorGreen, ColorBlack);

  const SpiSweepEntry* best = &spiSweep[0];
  for (size_t i = 0; i < SpiSweepCount; ++i) {
    if (spiSweep[i].clockHz == bestSpiClockHz) {
      best = &spiSweep[i];
    }
  }
  snprintf(line, sizeof(line), "LINE:%lu.%luFPS BLK:%lu.%luFPS",
           static_cast<unsigned long>(best->scanlineFpsTenths / 10),
           static_cast<unsigned long>(best->scanlineFpsTenths % 10),
           static_cast<unsigned long>(best->blockFpsTenths / 10),
           static_cast<unsigned long>(best->blockFpsTenths % 10));
  drawText(6, 82, line, ColorYellow, ColorBlack);

  if (!sdResult.mounted) {
    drawText(6, 100, "SD CARD: NO CARD", ColorYellow, ColorBlack);
  } else {
    snprintf(line, sizeof(line), "SD W:%lu R:%luKB/S %s",
             static_cast<unsigned long>(sdResult.writeKbps),
             static_cast<unsigned long>(sdResult.readKbps),
             sdResult.passed ? "PASS" : "FAIL");
    drawText(6, 100, line, sdResult.passed ? ColorGreen : ColorRed, ColorBlack);
  }

  if (i2cFound) {
    snprintf(line, sizeof(line), "PCF8575:%04X %lu/%lu/S",
             static_cast<unsigned>(pcfInitialState),
             static_cast<unsigned long>(i2c100kRps),
             static_cast<unsigned long>(i2c400kRps));
    drawText(6, 118, line, ColorGreen, ColorBlack);
  } else {
    drawText(6, 118, "PCF8575: NOT FOUND", ColorRed, ColorBlack);
  }

  snprintf(line, sizeof(line), "PSX: %s  I2S: %s",
           lastPsx.connected ? "CONN" : "NO PAD",
           audioReady ? "OK" : "FAIL");
  drawText(6, 134, line, ColorCyan, ColorBlack);

  snprintf(line, sizeof(line), "VS23 ID:%04X FRAG:%u%%",
           static_cast<unsigned>(video.deviceId()),
           static_cast<unsigned>(fragPct));
  drawText(6, 150, line, ColorGray, ColorBlack);

  drawFooter("1:SUM 2:SPI 3:MND 4:IO 5:GRD R:RUN");
  video.swapBuffers();
}

void showSpiSweepView() {
  if (!videoReady) {
    return;
  }
  activeView = ViewMode::SpiSweep;
  drawHeader("VS23S010 SPI CLOCK SWEEP");
  drawText(4, 22, "MHZ  VRAM  LINE FPS  BLK FPS", ColorCyan, ColorBlack);
  char line[42];
  for (size_t i = 0; i < SpiSweepCount; ++i) {
    const SpiSweepEntry& e = spiSweep[i];
    snprintf(line, sizeof(line), "%-4s %-4s  %2lu.%lu      %2lu.%lu",
             e.label,
             e.vramPass ? "PASS" : "FAIL",
             static_cast<unsigned long>(e.scanlineFpsTenths / 10),
             static_cast<unsigned long>(e.scanlineFpsTenths % 10),
             static_cast<unsigned long>(e.blockFpsTenths / 10),
             static_cast<unsigned long>(e.blockFpsTenths % 10));
    drawText(4, 38 + i * 16, line, e.vramPass ? ColorGreen : ColorRed, ColorBlack);
  }
  snprintf(line, sizeof(line), "ACTIVE CLOCK: %s MHZ", bestSpiLabel);
  drawText(4, 132, line, ColorYellow, ColorBlack);
  drawFooter("1:SUM 2:SPI 3:MND 4:IO 5:GRD R:RUN");
  video.swapBuffers();
}

void drawPeripheralMonitorFrame() {
  if (!videoReady) {
    return;
  }
  drawHeader("LIVE PERIPHERAL MONITOR");
  char line[42];

  uint16_t pcfState = 0xFFFF;
  const bool pcfOk = i2cFound && ioExpander.read16(pcfState);
  if (pcfOk) {
    snprintf(line, sizeof(line), "PCF8575 0X20: 0X%04X",
             static_cast<unsigned>(pcfState));
    drawText(6, 26, line, ColorGreen, ColorBlack);
    char bits[20];
    for (int b = 15; b >= 0; --b) {
      bits[15 - b] = (pcfState & (1U << b)) ? '1' : '0';
    }
    bits[16] = '\0';
    drawText(6, 40, bits, ColorWhite, ColorBlack);
  } else {
    drawText(6, 26, "PCF8575 0X20: OFFLINE", ColorRed, ColorBlack);
  }

  psx.poll(lastPsx);
  if (lastPsx.connected) {
    snprintf(line, sizeof(line), "PSX ID:%02X BTN:%04X",
             static_cast<unsigned>(lastPsx.deviceType),
             static_cast<unsigned>(lastPsx.buttons));
    drawText(6, 66, line, ColorGreen, ColorBlack);
    snprintf(line, sizeof(line), "L:%03u,%03u R:%03u,%03u",
             static_cast<unsigned>(lastPsx.lx),
             static_cast<unsigned>(lastPsx.ly),
             static_cast<unsigned>(lastPsx.rx),
             static_cast<unsigned>(lastPsx.ry));
    drawText(6, 80, line, ColorCyan, ColorBlack);
  } else {
    drawText(6, 66, "PSX J17: NO PAD", ColorYellow, ColorBlack);
  }

  snprintf(line, sizeof(line), "PS2 SC:0X%02X CH:%c",
           static_cast<unsigned>(lastScancode),
           (lastAscii >= 32 && lastAscii <= 126) ? lastAscii : ' ');
  drawText(6, 106, line, ColorWhite, ColorBlack);

  snprintf(line, sizeof(line), "HEAP:%luB FRAG:%u%%",
           static_cast<unsigned long>(ESP.getFreeHeap()),
           static_cast<unsigned>(ESP.getHeapFragmentation()));
  drawText(6, 134, line, ColorGray, ColorBlack);

  drawFooter("1:SUM 2:SPI 3:MND 4:IO 5:GRD R:RUN");
  video.swapBuffers();
}

void runAllBenchmarks() {
  Serial.println(F("[BENCH] === BASIC Engine ESP-12F Benchmark Suite ==="));
  runSystemStats();
  runCpuBench();
  runSdBench();
  if (videoReady) {
    drawHeader("RUNNING BENCHMARKS...");
    drawText(6, 30, "CPU & CRC32: DONE", ColorGreen, ColorBlack);
    drawText(6, 46, "SPI CLOCK SWEEP...", ColorYellow, ColorBlack);
    video.swapBuffers();
    runSpiSweep();
    renderMandelbrot(true);
  }
  runI2cBench();
  runPsxCheck();
  if (audioReady) {
    audio.playSineTone(880, 120);
  }
  Serial.println(F("[BENCH] === COMPLETE ==="));
  showScoreboard();
}
} // namespace

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println(F("[BENCH] BASIC Engine Rev.2 boot"));

  videoReady = video.begin(VIDEO_STD_PAL != 0);
  Serial.printf("[BENCH] VS23 init=%s DEVID=0x%04X\n",
                videoReady ? "PASS" : "FAIL",
                static_cast<unsigned>(video.deviceId()));

  audioReady = audio.begin(8000);
  Serial.printf("[BENCH] I2S init=%s\n", audioReady ? "PASS" : "FAIL");

  keyboard.begin();
  Serial.println(F("[BENCH] PS2 READY"));

  runAllBenchmarks();
}

void loop() {
  Ps2KeyEvent ev;
  if (keyboard.readKey(ev) && ev.pressed) {
    lastScancode = ev.scancode;
    lastAscii = ev.ascii;
    const char c = (ev.ascii >= 'a' && ev.ascii <= 'z')
                       ? static_cast<char>(ev.ascii - 32)
                       : ev.ascii;
    if (c == 'R') {
      runAllBenchmarks();
    } else if (c == '1') {
      showScoreboard();
    } else if (c == '2') {
      runSpiSweep();
      showSpiSweepView();
    } else if (c == '3') {
      activeView = ViewMode::Mandelbrot;
      renderMandelbrot(true);
    } else if (c == '4') {
      activeView = ViewMode::PeripheralMonitor;
      drawPeripheralMonitorFrame();
      lastMonitorTick = millis();
    } else if (c == '5') {
      activeView = ViewMode::CalibrationGrid;
      video.drawCalibrationGrid();
      video.swapBuffers();
    } else if (c == 'O' || (!ev.extended && ev.scancode == 0x07)) {
      if (audioReady) {
        audio.end();
      }
      OtaHal::runOtaPortal(video, keyboard);
    }
  }

  if (activeView == ViewMode::PeripheralMonitor &&
      millis() - lastMonitorTick >= 250) {
    lastMonitorTick = millis();
    drawPeripheralMonitorFrame();
  }
  yield();
}
