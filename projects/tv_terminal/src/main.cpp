#include <Arduino.h>
#include <Wire.h>
#include <stdio.h>
#include <string.h>

#include "hal/board_pins.h"
#include "hal/ota_hal.h"
#include "hal/pcf8575_hal.h"
#include "hal/ps2_hal.h"
#include "hal/psx_hal.h"
#include "hal/tiny_font.h"
#include "hal/vs23s010_hal.h"

// IMPORTANT: Do NOT initialize I2sAudioHal in tv_terminal!
// Keeping I2S off leaves GPIO3 (U0RXD) free for hardware UART Serial RX.

// Global instance required by hal/tiny_font.h
Vs23s010Hal video;

namespace {
constexpr uint16_t ScreenW = Vs23s010Hal::Width;
constexpr uint16_t ScreenH = Vs23s010Hal::Height;
constexpr uint8_t TermCols = 42;
constexpr uint8_t TermRows = 22;
constexpr uint8_t CellW = 6;
constexpr uint8_t CellH = 8;
constexpr uint16_t TermStartX = 2;
constexpr uint16_t TermStartY = 8;
constexpr uint32_t SpiClockHz = 14000000UL;

// ANSI 8-color table mapped to verified VS23S010 NTSC palette indices
constexpr uint8_t AnsiColors[8] = {
    0x00, // 0: Black
    0xE2, // 1: Red
    0x9C, // 2: Green
    0x87, // 3: Yellow
    0x78, // 4: Blue
    0xC5, // 5: Magenta
    0x1D, // 6: Cyan
    0xFF, // 7: White
};

constexpr uint8_t ColBg = 0x00;
constexpr uint8_t ColFg = 0xFF;
constexpr uint8_t ColBarBg = 0x71;
constexpr uint8_t ColBarFg = 0xFF;
constexpr uint8_t ColAccent = 0x1D;
constexpr uint8_t ColOk = 0x9C;
constexpr uint8_t ColWarn = 0x87;
constexpr uint8_t ColErr = 0xE2;

constexpr uint32_t BaudRates[] = {115200UL, 57600UL, 38400UL, 19200UL, 9600UL};
constexpr uint8_t BaudRateCount = sizeof(BaudRates) / sizeof(BaudRates[0]);

enum class ViewMode : uint8_t { Terminal, Monitor };
enum class AnsiState : uint8_t { Normal, Esc, Csi };

Ps2Hal keyboard;
Pcf8575Hal ioExpander;
PsxHal psx;

// Terminal cell buffers (1,848 bytes total)
char termChars[TermRows][TermCols];
uint8_t termAttrs[TermRows][TermCols]; // low nibble = fg, high nibble = bg
bool rowDirty[TermRows];
uint8_t stripBuf[CellH * ScreenW];

// Terminal state
ViewMode activeView = ViewMode::Terminal;
uint8_t curRow = 0;
uint8_t curCol = 0;
uint8_t prevCurRow = 0;
uint8_t prevCurCol = 0;
bool cursorVisible = true;
uint32_t lastBlinkMs = 0;
uint8_t curFg = 7;
uint8_t curBg = 0;
bool localEcho = false;
uint8_t baudIdx = 0;
uint32_t rxByteCount = 0;
uint32_t ansiCmdCount = 0;
bool statusDirty = true;
bool fullMonitorRedraw = true;

// ANSI CSI parser state
AnsiState ansiState = AnsiState::Normal;
char csiBuf[32];
uint8_t csiLen = 0;

// Input & peripheral state
bool ctrlDown = false;
uint8_t lastScancode = 0;
char lastAscii = 0;
bool pcfReady = false;
bool psxReady = false;
uint16_t pcfInputState = 0xFFFF;
uint16_t pcfOutputState = 0xFFFF;
PsxState lastPsx = {false, 0, 0, 128, 128, 128, 128};
uint8_t i2cAddrs[16];
uint8_t i2cCount = 0;
uint32_t lastMonitorTick = 0;
uint32_t lastStatusRefresh = 0;

uint8_t packAttr(uint8_t fg, uint8_t bg) {
  return static_cast<uint8_t>((fg & 0x07) | ((bg & 0x07) << 4));
}

void writeStripRowBoth(uint16_t startY) {
  for (uint8_t r = 0; r < CellH; ++r) {
    video.writeScanlineBoth(static_cast<uint16_t>(startY + r),
                            stripBuf + static_cast<uint32_t>(r) * ScreenW,
                            ScreenW);
  }
}

void drawStatusBars() {
  // Top status bar
  memset(stripBuf, ColBarBg, sizeof(stripBuf));
  char top[46];
  if (activeView == ViewMode::Terminal) {
    snprintf(top, sizeof(top), "VT100 %lu E:%s RX:%lu",
             static_cast<unsigned long>(BaudRates[baudIdx]),
             localEcho ? "ON" : "OFF",
             static_cast<unsigned long>(rxByteCount));
  } else {
    snprintf(top, sizeof(top), "IO/I2C MON  PCF:%s  I2C:%u",
             pcfReady ? "OK" : "NO", i2cCount);
  }
  drawTextToBuffer(stripBuf, ScreenW, CellH, 2, 0, top, ColBarFg, ColBarBg);
  writeStripRowBoth(0);

  // Bottom hint bar
  memset(stripBuf, ColBarBg, sizeof(stripBuf));
  const char* hint = (activeView == ViewMode::Terminal)
                         ? "F1:TRM F2:IO F3:BD F4:EC F12:OTA"
                         : "F1:TRM 0-F:PIN H/L:ALL S:SC F12:OTA";
  drawTextToBuffer(stripBuf, ScreenW, CellH, 2, 0, hint, ColWarn, ColBarBg);
  writeStripRowBoth(ScreenH - CellH);
  statusDirty = false;
}

void clearTerminal() {
  const uint8_t attr = packAttr(curFg, curBg);
  for (uint8_t r = 0; r < TermRows; ++r) {
    memset(termChars[r], ' ', TermCols);
    memset(termAttrs[r], attr, TermCols);
    rowDirty[r] = true;
  }
  curRow = 0;
  curCol = 0;
  prevCurRow = 0;
  prevCurCol = 0;
}

void scrollUp() {
  for (uint8_t r = 1; r < TermRows; ++r) {
    memcpy(termChars[r - 1], termChars[r], TermCols);
    memcpy(termAttrs[r - 1], termAttrs[r], TermCols);
    rowDirty[r - 1] = true;
  }
  const uint8_t attr = packAttr(curFg, curBg);
  memset(termChars[TermRows - 1], ' ', TermCols);
  memset(termAttrs[TermRows - 1], attr, TermCols);
  rowDirty[TermRows - 1] = true;
}

void putTermChar(char ch) {
  if (ch == '\r') {
    curCol = 0;
    return;
  }
  if (ch == '\n') {
    if (curRow + 1 < TermRows) {
      ++curRow;
    } else {
      scrollUp();
    }
    return;
  }
  if (ch == '\b' || ch == 0x7F) {
    if (curCol > 0) {
      --curCol;
      termChars[curRow][curCol] = ' ';
      termAttrs[curRow][curCol] = packAttr(curFg, curBg);
      rowDirty[curRow] = true;
    }
    return;
  }
  if (ch == '\t') {
    const uint8_t next = static_cast<uint8_t>((curCol + 4) & ~3U);
    curCol = (next < TermCols) ? next : static_cast<uint8_t>(TermCols - 1);
    return;
  }
  if (ch == 0x0C) {
    clearTerminal();
    return;
  }
  if (ch < 32 || ch > 126) {
    return;
  }

  termChars[curRow][curCol] = ch;
  termAttrs[curRow][curCol] = packAttr(curFg, curBg);
  rowDirty[curRow] = true;
  ++curCol;
  if (curCol >= TermCols) {
    curCol = 0;
    if (curRow + 1 < TermRows) {
      ++curRow;
    } else {
      scrollUp();
    }
  }
}

void writeTermString(const char* text) {
  while (text && *text) {
    putTermChar(*text++);
  }
}

void parseCsiParams(int* params, int& count, int maxParams) {
  count = 0;
  int value = 0;
  bool hasDigit = false;
  for (uint8_t i = 0; i < csiLen; ++i) {
    const char c = csiBuf[i];
    if (c >= '0' && c <= '9') {
      value = value * 10 + (c - '0');
      hasDigit = true;
    } else if (c == ';') {
      if (count < maxParams) {
        params[count++] = hasDigit ? value : 0;
      }
      value = 0;
      hasDigit = false;
    }
  }
  if (hasDigit || count > 0) {
    if (count < maxParams) {
      params[count++] = hasDigit ? value : 0;
    }
  }
}

void handleCsi(char finalChar) {
  int params[8] = {0};
  int count = 0;
  parseCsiParams(params, count, 8);
  ++ansiCmdCount;

  switch (finalChar) {
  case 'J': {
    const int mode = (count > 0) ? params[0] : 0;
    if (mode == 2 || mode == 3) {
      clearTerminal();
    } else if (mode == 0) {
      const uint8_t attr = packAttr(curFg, curBg);
      for (uint8_t c = curCol; c < TermCols; ++c) {
        termChars[curRow][c] = ' ';
        termAttrs[curRow][c] = attr;
      }
      rowDirty[curRow] = true;
      for (uint8_t r = static_cast<uint8_t>(curRow + 1); r < TermRows; ++r) {
        memset(termChars[r], ' ', TermCols);
        memset(termAttrs[r], attr, TermCols);
        rowDirty[r] = true;
      }
    }
    break;
  }
  case 'K': {
    const int mode = (count > 0) ? params[0] : 0;
    const uint8_t attr = packAttr(curFg, curBg);
    uint8_t start = curCol;
    uint8_t end = TermCols;
    if (mode == 1) {
      start = 0;
      end = static_cast<uint8_t>(curCol + 1 <= TermCols ? curCol + 1 : TermCols);
    } else if (mode == 2) {
      start = 0;
      end = TermCols;
    }
    for (uint8_t c = start; c < end; ++c) {
      termChars[curRow][c] = ' ';
      termAttrs[curRow][c] = attr;
    }
    rowDirty[curRow] = true;
    break;
  }
  case 'H':
  case 'f': {
    int r = (count >= 1 && params[0] > 0) ? (params[0] - 1) : 0;
    int c = (count >= 2 && params[1] > 0) ? (params[1] - 1) : 0;
    if (r >= TermRows) r = TermRows - 1;
    if (c >= TermCols) c = TermCols - 1;
    curRow = static_cast<uint8_t>(r);
    curCol = static_cast<uint8_t>(c);
    break;
  }
  case 'A': {
    const int n = (count > 0 && params[0] > 0) ? params[0] : 1;
    curRow = (curRow > n) ? static_cast<uint8_t>(curRow - n) : 0;
    break;
  }
  case 'B': {
    const int n = (count > 0 && params[0] > 0) ? params[0] : 1;
    curRow = (curRow + n < TermRows) ? static_cast<uint8_t>(curRow + n)
                                     : static_cast<uint8_t>(TermRows - 1);
    break;
  }
  case 'C': {
    const int n = (count > 0 && params[0] > 0) ? params[0] : 1;
    curCol = (curCol + n < TermCols) ? static_cast<uint8_t>(curCol + n)
                                     : static_cast<uint8_t>(TermCols - 1);
    break;
  }
  case 'D': {
    const int n = (count > 0 && params[0] > 0) ? params[0] : 1;
    curCol = (curCol > n) ? static_cast<uint8_t>(curCol - n) : 0;
    break;
  }
  case 'm': {
    if (count == 0) {
      curFg = 7;
      curBg = 0;
      break;
    }
    for (int i = 0; i < count; ++i) {
      const int p = params[i];
      if (p == 0) {
        curFg = 7;
        curBg = 0;
      } else if (p >= 30 && p <= 37) {
        curFg = static_cast<uint8_t>(p - 30);
      } else if (p >= 90 && p <= 97) {
        curFg = static_cast<uint8_t>(p - 90);
      } else if (p == 39) {
        curFg = 7;
      } else if (p >= 40 && p <= 47) {
        curBg = static_cast<uint8_t>(p - 40);
      } else if (p >= 100 && p <= 107) {
        curBg = static_cast<uint8_t>(p - 100);
      } else if (p == 49) {
        curBg = 0;
      } else if (p == 7) {
        const uint8_t tmp = curFg;
        curFg = curBg;
        curBg = tmp;
      }
    }
    break;
  }
  case 'n': {
    if (count > 0 && params[0] == 5) {
      // VT100 Device Status Report: OK
      Serial.print("\x1b[0n");
    } else if (count > 0 && params[0] == 6) {
      // VT100 Cursor Position Report (1-indexed)
      char reply[24];
      snprintf(reply, sizeof(reply), "\x1b[%u;%uR",
               static_cast<unsigned>(curRow + 1),
               static_cast<unsigned>(curCol + 1));
      Serial.print(reply);
    }
    break;
  }
  default:
    break;
  }
}

void feedAnsiByte(uint8_t byte) {
  const char ch = static_cast<char>(byte);
  switch (ansiState) {
  case AnsiState::Normal:
    if (byte == 0x1B) {
      ansiState = AnsiState::Esc;
    } else {
      putTermChar(ch);
    }
    break;
  case AnsiState::Esc:
    if (ch == '[') {
      ansiState = AnsiState::Csi;
      csiLen = 0;
    } else if (ch == 'c') {
      curFg = 7;
      curBg = 0;
      clearTerminal();
      ansiState = AnsiState::Normal;
    } else {
      ansiState = AnsiState::Normal;
    }
    break;
  case AnsiState::Csi:
    if ((byte >= 0x40 && byte <= 0x7E)) {
      handleCsi(ch);
      ansiState = AnsiState::Normal;
    } else if (csiLen < sizeof(csiBuf) - 1) {
      csiBuf[csiLen++] = ch;
    } else {
      ansiState = AnsiState::Normal;
    }
    break;
  }
}

void renderTerminalRow(uint8_t row) {
  memset(stripBuf, ColBg, sizeof(stripBuf));
  char single[2] = {' ', '\0'};
  for (uint8_t col = 0; col < TermCols; ++col) {
    single[0] = termChars[row][col];
    const uint8_t attr = termAttrs[row][col];
    uint8_t fg = AnsiColors[attr & 0x07];
    uint8_t bg = AnsiColors[(attr >> 4) & 0x07];
    if (cursorVisible && row == curRow && col == curCol) {
      const uint8_t tmp = fg;
      fg = bg;
      bg = (tmp == bg) ? ColAccent : tmp;
    }
    drawTextToBuffer(stripBuf, ScreenW, CellH,
                     static_cast<uint16_t>(TermStartX + col * CellW), 0,
                     single, fg, bg);
  }
  writeStripRowBoth(static_cast<uint16_t>(TermStartY + row * CellH));
  rowDirty[row] = false;
}

void flushTerminalView() {
  if (statusDirty) {
    drawStatusBars();
  }
  if (prevCurRow != curRow || prevCurCol != curCol) {
    rowDirty[prevCurRow] = true;
    rowDirty[curRow] = true;
    prevCurRow = curRow;
    prevCurCol = curCol;
  }
  for (uint8_t r = 0; r < TermRows; ++r) {
    if (rowDirty[r]) {
      renderTerminalRow(r);
    }
  }
}

void scanI2cBus() {
  i2cCount = 0;
  for (uint8_t addr = 0x03; addr <= 0x77; ++addr) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      if (i2cCount < sizeof(i2cAddrs)) {
        i2cAddrs[i2cCount++] = addr;
      }
    }
  }
  pcfReady = ioExpander.probe();
  statusDirty = true;
  fullMonitorRedraw = true;
}

void renderMonitorTextLine(uint16_t y, const char* text, uint8_t fg, uint8_t bg = ColBg) {
  memset(stripBuf, bg, sizeof(stripBuf));
  drawTextToBuffer(stripBuf, ScreenW, CellH, 4, 0, text, fg, bg);
  writeStripRowBoth(y);
}

void renderMonitorView() {
  if (fullMonitorRedraw) {
    video.fillRect(0, TermStartY, ScreenW, ScreenH - 2 * CellH, ColBg);
    fullMonitorRedraw = false;
    statusDirty = true;
  }
  if (statusDirty) {
    drawStatusBars();
  }

  if (pcfReady) {
    uint16_t state = 0;
    if (ioExpander.read16(state)) {
      pcfInputState = state;
    }
  }

  char line[46];
  snprintf(line, sizeof(line), "PCF8575 @0x%02X  IN:0x%04X  OUT:0x%04X",
           ioExpander.address(), pcfInputState, pcfOutputState);
  renderMonitorTextLine(16, line, pcfReady ? ColAccent : ColErr);

  // Port 0 (P00-P07)
  memset(stripBuf, ColBg, sizeof(stripBuf));
  drawTextToBuffer(stripBuf, ScreenW, CellH, 4, 0, "P0:", ColFg, ColBg);
  for (uint8_t bit = 0; bit < 8; ++bit) {
    const bool high = (pcfInputState & (1U << bit)) != 0;
    char lbl[4];
    snprintf(lbl, sizeof(lbl), "%u%c", bit, high ? 'H' : 'L');
    drawTextToBuffer(stripBuf, ScreenW, CellH,
                     static_cast<uint16_t>(26 + bit * 28), 0, lbl,
                     ColBg, high ? ColOk : ColErr);
  }
  writeStripRowBoth(30);

  // Port 1 (P10-P17 -> keys 8-9, A-F)
  memset(stripBuf, ColBg, sizeof(stripBuf));
  drawTextToBuffer(stripBuf, ScreenW, CellH, 4, 0, "P1:", ColFg, ColBg);
  for (uint8_t bit = 0; bit < 8; ++bit) {
    const uint8_t pin = static_cast<uint8_t>(bit + 8);
    const bool high = (pcfInputState & (1U << pin)) != 0;
    char lbl[4];
    snprintf(lbl, sizeof(lbl), "%X%c", pin, high ? 'H' : 'L');
    drawTextToBuffer(stripBuf, ScreenW, CellH,
                     static_cast<uint16_t>(26 + bit * 28), 0, lbl,
                     ColBg, high ? ColOk : ColErr);
  }
  writeStripRowBoth(44);

  // I2C Scanner results
  char i2cLine[46];
  int pos = snprintf(i2cLine, sizeof(i2cLine), "I2C BUS (%u):", i2cCount);
  if (i2cCount == 0) {
    snprintf(i2cLine + pos, sizeof(i2cLine) - pos, " NONE");
  } else {
    for (uint8_t i = 0; i < i2cCount && pos < 39; ++i) {
      pos += snprintf(i2cLine + pos, sizeof(i2cLine) - pos, " 0x%02X", i2cAddrs[i]);
    }
  }
  renderMonitorTextLine(62, i2cLine, i2cCount ? ColOk : ColWarn);

  // ESP-12F native ADC (TOUT, 0..1.0 V full scale on Rev.2 PCB)
  const int adcRaw = analogRead(A0);
  const int mv = (adcRaw * 1000) / 1023;
  snprintf(line, sizeof(line), "ADC A0: %4d / 1023 (%d.%02dV)",
           adcRaw, mv / 1000, (mv % 1000) / 10);
  renderMonitorTextLine(80, line, ColFg);

  memset(stripBuf, ColBg, sizeof(stripBuf));
  const uint16_t barW = static_cast<uint16_t>((adcRaw * 240UL) / 1023UL);
  for (uint8_t r = 1; r < 7; ++r) {
    memset(stripBuf + r * ScreenW + 8, ColBarBg, 240);
    if (barW > 0) {
      memset(stripBuf + r * ScreenW + 8, ColAccent, barW);
    }
  }
  writeStripRowBoth(90);

  // PSX status
  if (psxReady) {
    PsxState st;
    if (psx.poll(st)) lastPsx = st;
    else lastPsx.connected = false;
  }
  snprintf(line, sizeof(line), "PSX J17: %s  BTN:0x%04X",
           lastPsx.connected ? "OK " : "OFF", lastPsx.buttons);
  renderMonitorTextLine(108, line, lastPsx.connected ? ColOk : ColWarn);

  // PS/2 & System info
  snprintf(line, sizeof(line), "PS/2: CODE=0x%02X ASCII=%c",
           lastScancode, (lastAscii >= 32 && lastAscii <= 126) ? lastAscii : '.');
  renderMonitorTextLine(122, line, ColFg);

  snprintf(line, sizeof(line), "BAUD:%lu  RX:%lu  ANSI:%lu",
           static_cast<unsigned long>(BaudRates[baudIdx]),
           static_cast<unsigned long>(rxByteCount),
           static_cast<unsigned long>(ansiCmdCount));
  renderMonitorTextLine(136, line, ColFg);

  snprintf(line, sizeof(line), "HEAP:%luB FRAG:%u%% UP:%lus",
           static_cast<unsigned long>(ESP.getFreeHeap()),
           ESP.getHeapFragmentation(),
           static_cast<unsigned long>(millis() / 1000UL));
  renderMonitorTextLine(150, line, ColAccent);

  renderMonitorTextLine(168, "UART RX: GPIO3 ACTIVE (I2S OFF)", ColOk);
}

void switchView(ViewMode view) {
  if (activeView == view) return;
  activeView = view;
  statusDirty = true;
  if (activeView == ViewMode::Terminal) {
    video.fillRect(0, TermStartY, ScreenW, ScreenH - 2 * CellH, ColBg);
    for (uint8_t r = 0; r < TermRows; ++r) rowDirty[r] = true;
  } else {
    fullMonitorRedraw = true;
  }
}

void cycleBaudRate() {
  baudIdx = static_cast<uint8_t>((baudIdx + 1) % BaudRateCount);
  Serial.updateBaudRate(BaudRates[baudIdx]);
  statusDirty = true;
}

void sendSerialByte(uint8_t b) {
  Serial.write(b);
  if (localEcho) {
    feedAnsiByte(b);
  }
}

void handlePs2() {
  Ps2KeyEvent ev;
  while (keyboard.readKey(ev)) {
    if (!ev.extended && ev.scancode == 0x14) {
      ctrlDown = ev.pressed;
      continue;
    }
    if (!ev.pressed) continue;

    lastScancode = ev.scancode;
    lastAscii = ev.ascii;

    // Global hotkeys
    if (!ev.extended) {
      if (ev.scancode == 0x05) { switchView(ViewMode::Terminal); continue; } // F1
      if (ev.scancode == 0x06) { switchView(ViewMode::Monitor); continue; }  // F2
      if (ev.scancode == 0x04) { cycleBaudRate(); continue; }                // F3
      if (ev.scancode == 0x0C) { localEcho = !localEcho; statusDirty = true; continue; } // F4
      if (ev.scancode == 0x07) { OtaHal::runOtaPortal(video, keyboard); }                  // F12

      if (ctrlDown) {
        if (ev.scancode == 0x4B) { clearTerminal(); continue; }              // Ctrl+L
        if (ev.scancode == 0x32) { cycleBaudRate(); continue; }              // Ctrl+B
        if (ev.scancode == 0x24) { localEcho = !localEcho; statusDirty = true; continue; } // Ctrl+E
        if (ev.scancode == 0x3A) {                                           // Ctrl+M
          switchView(activeView == ViewMode::Terminal ? ViewMode::Monitor : ViewMode::Terminal);
          continue;
        }
        if (ev.ascii >= 'a' && ev.ascii <= 'z') {
          sendSerialByte(static_cast<uint8_t>(ev.ascii - 'a' + 1));
          continue;
        }
        if (ev.ascii >= 'A' && ev.ascii <= 'Z') {
          sendSerialByte(static_cast<uint8_t>(ev.ascii - 'A' + 1));
          continue;
        }
      }
    }

    if (activeView == ViewMode::Monitor) {
      char c = ev.ascii;
      if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
      if (c >= '0' && c <= '9') {
        const uint8_t pin = static_cast<uint8_t>(c - '0');
        pcfOutputState ^= static_cast<uint16_t>(1U << pin);
        if (pcfReady) ioExpander.write16(pcfOutputState);
      } else if (c >= 'A' && c <= 'F') {
        const uint8_t pin = static_cast<uint8_t>(10 + (c - 'A'));
        pcfOutputState ^= static_cast<uint16_t>(1U << pin);
        if (pcfReady) ioExpander.write16(pcfOutputState);
      } else if (c == 'H' || c == 'h') {
        pcfOutputState = 0xFFFF;
        if (pcfReady) ioExpander.write16(pcfOutputState);
      } else if (c == 'L' || c == 'l') {
        pcfOutputState = 0x0000;
        if (pcfReady) ioExpander.write16(pcfOutputState);
      } else if (c == 'S' || c == 's') {
        scanI2cBus();
      }
      continue;
    }

    // Terminal mode UART transmission
    if (ev.extended) {
      if (ev.scancode == 0x75) { Serial.print("\x1b[A"); continue; } // Up
      if (ev.scancode == 0x72) { Serial.print("\x1b[B"); continue; } // Down
      if (ev.scancode == 0x74) { Serial.print("\x1b[C"); continue; } // Right
      if (ev.scancode == 0x6B) { Serial.print("\x1b[D"); continue; } // Left
      continue;
    }
    if (ev.scancode == 0x76) { sendSerialByte(0x1B); continue; }     // Esc
    if (ev.ascii == '\n') {
      Serial.write('\r');
      if (localEcho) {
        putTermChar('\r');
        putTermChar('\n');
      }
    } else if (ev.ascii != 0) {
      sendSerialByte(static_cast<uint8_t>(ev.ascii));
    }
  }
}

void printBootBanner() {
  clearTerminal();
  curFg = 6; writeTermString("==========================================\r\n");
  curFg = 7; writeTermString("  BASIC ENGINE REV.2 - VT100 TV TERMINAL  \r\n");
  curFg = 6; writeTermString("==========================================\r\n");
  curFg = 7;
  char line[46];
  snprintf(line, sizeof(line), "UART: %lu 8N1 (GPIO3 RX / I2S OFF)\r\n",
           static_cast<unsigned long>(BaudRates[baudIdx]));
  writeTermString(line);
  snprintf(line, sizeof(line), "PCF8575(0x%02X): %s  I2C DEVS: %u\r\n",
           ioExpander.address(), pcfReady ? "OK" : "NOT FOUND", i2cCount);
  curFg = pcfReady ? 2 : 1;
  writeTermString(line);
  curFg = 3;
  writeTermString("F1:TERM F2:IO/I2C F3:BAUD F4:ECHO ^L:CLR\r\n");
  curFg = 7;
  writeTermString("\r\nREADY> ");
}

} // namespace

void setup() {
  Serial.setRxBufferSize(1024);
  Serial.begin(BaudRates[baudIdx]);
  delay(80);
  Serial.println();

  const bool videoReady = video.begin(VIDEO_STD_PAL != 0);
  if (videoReady) {
    video.setSpiClockHz(SpiClockHz);
  }
  keyboard.begin();
  ioExpander.begin(100000UL);
  scanI2cBus();
  psxReady = videoReady && psx.begin(video);

  printBootBanner();
  drawStatusBars();
  flushTerminalView();

  // Single-shot boot summary on TX (do not spam unsolicited data during terminal use)
  char addrList[48] = {0};
  int pos = 0;
  if (i2cCount == 0) {
    strcpy(addrList, "none");
  } else {
    for (uint8_t i = 0; i < i2cCount && pos < 40; ++i) {
      pos += snprintf(addrList + pos, sizeof(addrList) - pos,
                      "%s0x%02X", i ? "," : "", i2cAddrs[i]);
    }
  }
  Serial.printf("[TERM] READY baud=%lu pcf8575=%s(0x%02X) i2c_count=%u addrs=%s psx=%s heap=%lu\r\n",
                static_cast<unsigned long>(BaudRates[baudIdx]),
                pcfReady ? "OK" : "NO",
                ioExpander.address(),
                i2cCount,
                addrList,
                psxReady ? "OK" : "NO",
                static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
  // Drain burst UART RX cleanly (up to 256 bytes or 12 ms per pass)
  const uint32_t rxStartMs = millis();
  uint16_t rxBatch = 0;
  while (Serial.available() > 0 && rxBatch < 256 && (millis() - rxStartMs) < 12UL) {
    const int c = Serial.read();
    if (c >= 0) {
      ++rxByteCount;
      ++rxBatch;
      feedAnsiByte(static_cast<uint8_t>(c));
    }
  }
  if (rxBatch > 0 && activeView == ViewMode::Terminal) {
    statusDirty = true;
  }

  handlePs2();

  const uint32_t nowMs = millis();
  if (activeView == ViewMode::Terminal) {
    if (nowMs - lastBlinkMs >= 450UL) {
      lastBlinkMs = nowMs;
      cursorVisible = !cursorVisible;
      rowDirty[curRow] = true;
    }
    if (rxBatch > 0 || statusDirty || (nowMs - lastStatusRefresh >= 500UL)) {
      if (nowMs - lastStatusRefresh >= 500UL) {
        lastStatusRefresh = nowMs;
      }
      flushTerminalView();
    }
  } else {
    if (fullMonitorRedraw || nowMs - lastMonitorTick >= 150UL) {
      lastMonitorTick = nowMs;
      renderMonitorView();
    }
  }

  yield();
}
