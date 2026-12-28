#ifndef BASICENGINE_PS2_HAL_H
#define BASICENGINE_PS2_HAL_H

#include <Arduino.h>

struct Ps2KeyEvent {
  uint8_t scancode;
  char ascii;
  bool pressed;
  bool extended;
};

class Ps2Hal {
public:
  void begin();
  bool available();
  bool readKey(Ps2KeyEvent& event);
};

#endif
