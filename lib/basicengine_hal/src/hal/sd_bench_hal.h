#ifndef BASICENGINE_SD_BENCH_HAL_H
#define BASICENGINE_SD_BENCH_HAL_H

#include <Arduino.h>

struct SdBenchResult {
  bool mounted;
  bool passed;
  uint8_t clockMhz;
  uint8_t errorCode;
  uint8_t errorData;
  uint32_t capacityMb;
  uint32_t writeKbps;
  uint32_t readKbps;
  uint32_t crc32;
};

class SdBenchHal {
public:
  SdBenchResult runReadWriteTest(uint32_t totalBytes = 65536UL,
                                 const char* testPath = "/__be_bench.bin");
};

#endif
