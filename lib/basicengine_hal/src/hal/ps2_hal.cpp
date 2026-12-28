#include "ps2_hal.h"

#include "board_pins.h"

namespace {
constexpr uint8_t QueueSize = 128;
volatile uint8_t scanQueue[QueueSize];
volatile uint8_t queueHead = 0;
volatile uint8_t queueTail = 0;
volatile uint8_t receiveBit = 0;
volatile uint8_t receiveData = 0;
volatile uint8_t receiveParity = 1;
volatile bool receiveValid = false;
bool extendedPrefix = false;
bool breakNext = false;
bool leftShift = false;
bool rightShift = false;
bool capsLock = false;

void IRAM_ATTR ps2ClockIsr() {
  const bool dataHigh = (GPIO_REG_READ(GPIO_IN_ADDRESS) & (1UL << BoardPins::Ps2Data)) != 0;

  if (receiveBit == 0) {
    receiveData = 0;
    receiveParity = 1;
    receiveValid = !dataHigh;
    receiveBit = 1;
    return;
  }

  if (receiveBit <= 8) {
    if (dataHigh) {
      receiveData |= static_cast<uint8_t>(1U << (receiveBit - 1));
      receiveParity ^= 1;
    }
  } else if (receiveBit == 9) {
    receiveValid = receiveValid && (dataHigh == (receiveParity != 0));
  } else {
    if (dataHigh && receiveValid) {
      const uint8_t next = static_cast<uint8_t>((queueHead + 1) & (QueueSize - 1));
      if (next != queueTail) {
        scanQueue[queueHead] = receiveData;
        queueHead = next;
      }
    }
    receiveBit = 0;
    return;
  }
  ++receiveBit;
}

bool popScancode(uint8_t& value) {
  noInterrupts();
  if (queueHead == queueTail) {
    interrupts();
    return false;
  }
  value = scanQueue[queueTail];
  queueTail = static_cast<uint8_t>((queueTail + 1) & (QueueSize - 1));
  interrupts();
  return true;
}

char translateScancode(uint8_t code, bool shifted) {
  switch (code) {
  case 0x29: return ' ';
  case 0x0d: return '\t';
  case 0x5a: return '\n';
  case 0x66: return '\b';
  case 0x1c: return shifted ? 'A' : 'a';
  case 0x32: return shifted ? 'B' : 'b';
  case 0x21: return shifted ? 'C' : 'c';
  case 0x23: return shifted ? 'D' : 'd';
  case 0x24: return shifted ? 'E' : 'e';
  case 0x2b: return shifted ? 'F' : 'f';
  case 0x34: return shifted ? 'G' : 'g';
  case 0x33: return shifted ? 'H' : 'h';
  case 0x43: return shifted ? 'I' : 'i';
  case 0x3b: return shifted ? 'J' : 'j';
  case 0x42: return shifted ? 'K' : 'k';
  case 0x4b: return shifted ? 'L' : 'l';
  case 0x3a: return shifted ? 'M' : 'm';
  case 0x31: return shifted ? 'N' : 'n';
  case 0x44: return shifted ? 'O' : 'o';
  case 0x4d: return shifted ? 'P' : 'p';
  case 0x15: return shifted ? 'Q' : 'q';
  case 0x2d: return shifted ? 'R' : 'r';
  case 0x1b: return shifted ? 'S' : 's';
  case 0x2c: return shifted ? 'T' : 't';
  case 0x3c: return shifted ? 'U' : 'u';
  case 0x2a: return shifted ? 'V' : 'v';
  case 0x1d: return shifted ? 'W' : 'w';
  case 0x22: return shifted ? 'X' : 'x';
  case 0x35: return shifted ? 'Y' : 'y';
  case 0x1a: return shifted ? 'Z' : 'z';
  case 0x16: return shifted ? '!' : '1';
  case 0x1e: return shifted ? '@' : '2';
  case 0x26: return shifted ? '#' : '3';
  case 0x25: return shifted ? '$' : '4';
  case 0x2e: return shifted ? '%' : '5';
  case 0x36: return shifted ? '^' : '6';
  case 0x3d: return shifted ? '&' : '7';
  case 0x3e: return shifted ? '*' : '8';
  case 0x46: return shifted ? '(' : '9';
  case 0x45: return shifted ? ')' : '0';
  case 0x4e: return shifted ? '_' : '-';
  case 0x55: return shifted ? '+' : '=';
  case 0x54: return shifted ? '{' : '[';
  case 0x5b: return shifted ? '}' : ']';
  case 0x5d: return shifted ? '|' : '\\';
  case 0x4c: return shifted ? ':' : ';';
  case 0x52: return shifted ? '"' : '\'';
  case 0x41: return shifted ? '<' : ',';
  case 0x49: return shifted ? '>' : '.';
  case 0x4a: return shifted ? '?' : '/';
  case 0x0e: return shifted ? '~' : '`';
  default: return 0;
  }
}
}

void Ps2Hal::begin() {
  pinMode(BoardPins::Ps2Clock, INPUT_PULLUP);
  pinMode(BoardPins::Ps2Data, INPUT_PULLUP);

  noInterrupts();
  queueHead = 0;
  queueTail = 0;
  receiveBit = 0;
  receiveData = 0;
  receiveParity = 1;
  receiveValid = false;
  interrupts();

  extendedPrefix = false;
  breakNext = false;
  leftShift = false;
  rightShift = false;
  capsLock = false;
  attachInterrupt(BoardPins::Ps2Clock, ps2ClockIsr, FALLING);
}

bool Ps2Hal::available() {
  return queueHead != queueTail;
}

bool Ps2Hal::readKey(Ps2KeyEvent& event) {
  uint8_t code = 0;
  while (popScancode(code)) {
    if (code == 0xe0 || code == 0xe1) {
      extendedPrefix = true;
      continue;
    }
    if (code == 0xf0) {
      breakNext = true;
      continue;
    }

    const bool released = breakNext;
    breakNext = false;
    const bool extended = extendedPrefix;
    extendedPrefix = false;

    if (!extended && code == 0x12) {
      leftShift = !released;
      event = {code, 0, !released, false};
      return true;
    }
    if (!extended && code == 0x59) {
      rightShift = !released;
      event = {code, 0, !released, false};
      return true;
    }
    if (!extended && code == 0x58 && released) {
      capsLock = !capsLock;
    }

    char value = 0;
    if (!released && !extended) {
      value = translateScancode(code, leftShift || rightShift);
      if (capsLock && value >= 'a' && value <= 'z') {
        value = static_cast<char>(value - 'a' + 'A');
      } else if (capsLock && value >= 'A' && value <= 'Z') {
        value = static_cast<char>(value - 'A' + 'a');
      }
    }
    event = {code, value, !released, extended};
    return true;
  }
  return false;
}

