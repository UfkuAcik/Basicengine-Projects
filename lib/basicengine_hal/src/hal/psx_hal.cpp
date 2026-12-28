#include "psx_hal.h"

#include "board_pins.h"

bool PsxHal::begin(Vs23s010Hal& video) {
  video_ = &video;
  bool ok = true;
  ok &= video_->setGpioMode(BoardPins::Vs23PsxDataPin, false);
  ok &= video_->setGpioMode(BoardPins::Vs23PsxCmdPin, true);
  ok &= video_->setGpioMode(BoardPins::Vs23PsxAttPin, true);
  ok &= video_->setGpioMode(BoardPins::Vs23PsxClkPin, true);
  ok &= video_->writeGpio(BoardPins::Vs23PsxAttPin, true);
  ok &= video_->writeGpio(BoardPins::Vs23PsxClkPin, true);
  ok &= video_->writeGpio(BoardPins::Vs23PsxCmdPin, true);
  initialized_ = ok;
  return ok;
}

uint8_t PsxHal::transferByte(uint8_t outByte) {
  uint8_t inByte = 0;
  for (uint8_t bit = 0; bit < 8; ++bit) {
    video_->writeGpio(BoardPins::Vs23PsxCmdPin, (outByte & (1U << bit)) != 0);
    video_->writeGpio(BoardPins::Vs23PsxClkPin, false);
    delayMicroseconds(6);
    if (video_->readGpio(BoardPins::Vs23PsxDataPin)) {
      inByte |= static_cast<uint8_t>(1U << bit);
    }
    video_->writeGpio(BoardPins::Vs23PsxClkPin, true);
    delayMicroseconds(6);
  }
  delayMicroseconds(12);
  return inByte;
}

bool PsxHal::poll(PsxState& out) {
  out = {false, 0x00, 0x0000, 128, 128, 128, 128};
  if (!initialized_ || !video_) {
    return false;
  }

  video_->writeGpio(BoardPins::Vs23PsxAttPin, false);
  delayMicroseconds(12);

  (void)transferByte(0x01);
  const uint8_t devId = transferByte(0x42);
  const uint8_t magic = transferByte(0x00);
  if (magic != 0x5A) {
    video_->writeGpio(BoardPins::Vs23PsxAttPin, true);
    return false;
  }

  const uint8_t b0 = transferByte(0x00);
  const uint8_t b1 = transferByte(0x00);
  out.connected = (devId == 0x41 || devId == 0x73 || devId == 0x53);
  out.deviceType = devId;
  out.buttons = static_cast<uint16_t>(~(static_cast<uint16_t>(b0) |
                                        (static_cast<uint16_t>(b1) << 8)));

  if (devId == 0x73 || devId == 0x53) {
    out.rx = transferByte(0x00);
    out.ry = transferByte(0x00);
    out.lx = transferByte(0x00);
    out.ly = transferByte(0x00);
  }

  video_->writeGpio(BoardPins::Vs23PsxAttPin, true);
  video_->writeGpio(BoardPins::Vs23PsxCmdPin, true);
  return out.connected;
}
