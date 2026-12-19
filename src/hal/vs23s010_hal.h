#ifndef BASICENGINE_VS23S010_HAL_H
#define BASICENGINE_VS23S010_HAL_H

#include <Arduino.h>

#ifndef VIDEO_STD_PAL
#define VIDEO_STD_PAL 0
#endif
// VIDEO_STD_PAL=0 selects the default NTSC mode; set it to 1 for PAL.

class Vs23s010Hal {
public:
  static constexpr uint16_t Width = 256;
  static constexpr uint16_t Height = 192;
  static constexpr uint32_t VramSize = 128UL * 1024UL;

  bool begin(bool palMode);
  bool setSpiClockHz(uint32_t hz);
  bool testVramPattern();
  void setPalette256(const uint8_t* palette);
  void writeScanline(uint16_t y, const uint8_t* pixels, uint16_t len);
  bool writeScanlineBoth(uint16_t y, const uint8_t* pixels, uint16_t len);
  bool writeScanlineBlock(uint16_t startY, uint8_t rowCount,
                          const uint8_t* pixels);
  void fillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t color);
  void drawColorBars();
  bool isInVBlank();
  void swapBuffersNow();
  void swapBuffers();

private:
  bool writeVram(uint32_t address, uint8_t* data, uint32_t length);
  bool readVram(uint32_t address, uint8_t* data, uint32_t length);
  bool writeVramByte(uint32_t address, uint8_t value);
  bool readVramByte(uint32_t address, uint8_t& value);
  bool writeRegister(uint8_t command, uint16_t value);
  bool writeByteRegister(uint8_t command, uint8_t value);
  bool fillWords(uint32_t wordAddress, uint32_t wordCount, uint16_t value);
  bool writeLineIndex(uint16_t line, uint16_t wordAddress,
                      uint32_t indexStartBytes);
  bool initializeVideo(bool palMode);
  bool updatePictureIndexes(uint32_t bufferBase);
  bool readCurrentLine(uint16_t& line);
  bool waitForVerticalBlank();
  bool writeScanlineAt(uint32_t bufferBase, uint16_t y,
                       const uint8_t* pixels, uint16_t len);

  uint8_t palette_[256];
  uint32_t frontBuffer_ = 0;
  uint32_t backBuffer_ = 0;
  uint32_t indexStartBytes_ = 0;
  uint16_t lineStride_ = 0;
  uint16_t firstPictureLine_ = 0;
  uint16_t rasterLines_ = 0;
  bool initialized_ = false;
};

#endif
