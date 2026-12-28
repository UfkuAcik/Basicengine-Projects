#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "hal/board_pins.h"
#include "hal/i2s_audio_hal.h"
#include "hal/ota_hal.h"
#include "hal/ps2_hal.h"
#include "hal/psx_hal.h"
#include "hal/tiny_font.h"
#include "hal/vs23s010_hal.h"

// Global instance required by hal/tiny_font.h
Vs23s010Hal video;

namespace {
constexpr uint16_t ScreenW = Vs23s010Hal::Width;
constexpr uint16_t ScreenH = Vs23s010Hal::Height;
constexpr uint16_t StripH = 16;
constexpr uint16_t StripCount = ScreenH / StripH;
constexpr uint16_t HudBottom = 16;
constexpr uint32_t SpiClockHz = 14000000UL;
constexpr uint32_t AudioSampleRate = 8000UL;

// Verified VS23S010 NTSC native palette indices
constexpr uint8_t ColBlack = 0x00;
constexpr uint8_t ColGray = 0x05;
constexpr uint8_t ColDarkBlue = 0x71;
constexpr uint8_t ColBlue = 0x78;
constexpr uint8_t ColCyan = 0x1D;
constexpr uint8_t ColGreen = 0x9C;
constexpr uint8_t ColYellow = 0x87;
constexpr uint8_t ColRed = 0xE2;
constexpr uint8_t ColMagenta = 0xC5;
constexpr uint8_t ColWhite = 0xFF;

// 4-bit palette LUT for PROGMEM sprites (index 0 = transparent)
const uint8_t SpritePalette[16] PROGMEM = {
    ColBlack,    // 0: transparent
    ColWhite,    // 1: bright white
    ColCyan,     // 2: cyan
    ColBlue,     // 3: blue
    ColGreen,    // 4: green
    ColYellow,   // 5: yellow
    ColRed,      // 6: red
    ColMagenta,  // 7: magenta
    ColGray,     // 8: gray
    ColDarkBlue, // 9: dark blue
    ColYellow, ColCyan, ColRed, ColGreen, ColWhite, ColGray};

// PSX active-high button masks (inverted from active-low protocol bytes)
constexpr uint16_t PsxSelect = 0x0001;
constexpr uint16_t PsxStart = 0x0008;
constexpr uint16_t PsxUp = 0x0010;
constexpr uint16_t PsxRight = 0x0020;
constexpr uint16_t PsxDown = 0x0040;
constexpr uint16_t PsxLeft = 0x0080;
constexpr uint16_t PsxTriangle = 0x1000;
constexpr uint16_t PsxCircle = 0x2000;
constexpr uint16_t PsxCross = 0x4000;
constexpr uint16_t PsxSquare = 0x8000;

// ---------------------------------------------------------------------------
// PROGMEM 16x16 packed 4-bit sprites (8 bytes/row, high nibble = left pixel)
// ---------------------------------------------------------------------------

// Player starfighter (up-facing)
const uint8_t SpritePlayer[16 * 8] PROGMEM = {
    0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x12, 0x21, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x12, 0x21, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x23, 0x32, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x23, 0x32, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x11, 0x12, 0x21, 0x11, 0x00, 0x00,
    0x00, 0x02, 0x11, 0x11, 0x11, 0x11, 0x20, 0x00,
    0x00, 0x22, 0x31, 0x11, 0x11, 0x13, 0x22, 0x00,
    0x02, 0x23, 0x33, 0x12, 0x21, 0x33, 0x32, 0x20,
    0x22, 0x33, 0x31, 0x12, 0x21, 0x13, 0x33, 0x22,
    0x26, 0x00, 0x11, 0x01, 0x10, 0x11, 0x00, 0x62,
    0x00, 0x00, 0x08, 0x08, 0x80, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x00, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x60, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// Enemy 0: Scout dart (red / yellow)
const uint8_t SpriteScout[16 * 8] PROGMEM = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x66, 0x00, 0x00, 0x00, 0x00, 0x66, 0x00,
    0x00, 0x65, 0x60, 0x06, 0x60, 0x06, 0x56, 0x00,
    0x06, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x60,
    0x06, 0x66, 0x55, 0x66, 0x66, 0x55, 0x66, 0x60,
    0x00, 0x66, 0x51, 0x65, 0x56, 0x15, 0x66, 0x00,
    0x00, 0x06, 0x66, 0x66, 0x66, 0x66, 0x60, 0x00,
    0x00, 0x06, 0x60, 0x66, 0x66, 0x06, 0x60, 0x00,
    0x00, 0x00, 0x60, 0x06, 0x60, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x06, 0x60, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x05, 0x50, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// Enemy 1: Cruiser (magenta / cyan)
const uint8_t SpriteCruiser[16 * 8] PROGMEM = {
    0x00, 0x00, 0x00, 0x77, 0x77, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x77, 0x71, 0x17, 0x77, 0x00, 0x00,
    0x00, 0x77, 0x72, 0x27, 0x72, 0x27, 0x77, 0x00,
    0x07, 0x72, 0x27, 0x77, 0x77, 0x72, 0x27, 0x70,
    0x77, 0x77, 0x77, 0x75, 0x57, 0x77, 0x77, 0x77,
    0x77, 0x71, 0x77, 0x51, 0x15, 0x77, 0x17, 0x77,
    0x77, 0x07, 0x77, 0x75, 0x57, 0x77, 0x70, 0x77,
    0x70, 0x00, 0x77, 0x77, 0x77, 0x77, 0x00, 0x07,
    0x00, 0x00, 0x07, 0x72, 0x27, 0x70, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x72, 0x27, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x07, 0x70, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x20, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// Enemy 2: Asteroid / Meteor (gray / yellow ore veins)
const uint8_t SpriteMeteor[16 * 8] PROGMEM = {
    0x00, 0x00, 0x08, 0x88, 0x88, 0x00, 0x00, 0x00,
    0x00, 0x08, 0x88, 0x11, 0x88, 0x80, 0x00, 0x00,
    0x00, 0x88, 0x18, 0x88, 0x85, 0x88, 0x80, 0x00,
    0x08, 0x88, 0x88, 0x88, 0x55, 0x88, 0x88, 0x00,
    0x08, 0x85, 0x88, 0x88, 0x88, 0x81, 0x88, 0x80,
    0x88, 0x55, 0x88, 0x88, 0x88, 0x88, 0x88, 0x80,
    0x88, 0x88, 0x88, 0x08, 0x88, 0x88, 0x88, 0x80,
    0x88, 0x88, 0x80, 0x08, 0x88, 0x58, 0x88, 0x00,
    0x08, 0x88, 0x88, 0x88, 0x85, 0x58, 0x88, 0x00,
    0x08, 0x81, 0x88, 0x88, 0x88, 0x88, 0x80, 0x00,
    0x00, 0x88, 0x88, 0x88, 0x88, 0x88, 0x00, 0x00,
    0x00, 0x08, 0x88, 0x88, 0x88, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x08, 0x88, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// 8x8 Power-Up diamond (green / yellow / white)
const uint8_t SpritePowerUp[8 * 4] PROGMEM = {
    0x00, 0x04, 0x40, 0x00,
    0x00, 0x45, 0x54, 0x00,
    0x04, 0x51, 0x15, 0x40,
    0x45, 0x14, 0x41, 0x54,
    0x45, 0x15, 0x51, 0x54,
    0x04, 0x51, 0x15, 0x40,
    0x00, 0x45, 0x54, 0x00,
    0x00, 0x04, 0x40, 0x00,
};

// Subtle 16x16 scrolling space grid tile (1-bit mask)
const uint16_t BgTileMask[16] PROGMEM = {
    0x8000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
    0x8010, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
};

// ---------------------------------------------------------------------------
// 3-Voice Chiptune Sequencer (8 kHz unsigned 8-bit PCM)
// ---------------------------------------------------------------------------
// Phase increment = freq * 65536 / 8000
constexpr uint16_t NotePhase(float hz) {
  return static_cast<uint16_t>(hz * 65536.0f / static_cast<float>(AudioSampleRate) + 0.5f);
}

// Retro arcade minor-pentatonic lead (32 steps @ ~130 ms/step)
const uint16_t LeadNotes[32] PROGMEM = {
    NotePhase(329.63f), NotePhase(0.0f),    NotePhase(392.00f), NotePhase(440.00f),
    NotePhase(523.25f), NotePhase(0.0f),    NotePhase(440.00f), NotePhase(392.00f),
    NotePhase(329.63f), NotePhase(0.0f),    NotePhase(293.66f), NotePhase(329.63f),
    NotePhase(392.00f), NotePhase(392.00f), NotePhase(0.0f),    NotePhase(293.66f),
    NotePhase(329.63f), NotePhase(0.0f),    NotePhase(440.00f), NotePhase(523.25f),
    NotePhase(587.33f), NotePhase(0.0f),    NotePhase(523.25f), NotePhase(493.88f),
    NotePhase(440.00f), NotePhase(392.00f), NotePhase(329.63f), NotePhase(293.66f),
    NotePhase(261.63f), NotePhase(293.66f), NotePhase(329.63f), NotePhase(0.0f),
};

const uint16_t BassNotes[32] PROGMEM = {
    NotePhase(110.00f), NotePhase(110.00f), NotePhase(110.00f), NotePhase(164.81f),
    NotePhase(130.81f), NotePhase(130.81f), NotePhase(130.81f), NotePhase(196.00f),
    NotePhase(146.83f), NotePhase(146.83f), NotePhase(146.83f), NotePhase(220.00f),
    NotePhase(164.81f), NotePhase(164.81f), NotePhase(196.00f), NotePhase(146.83f),
    NotePhase(110.00f), NotePhase(110.00f), NotePhase(130.81f), NotePhase(164.81f),
    NotePhase(146.83f), NotePhase(146.83f), NotePhase(196.00f), NotePhase(146.83f),
    NotePhase(130.81f), NotePhase(110.00f), NotePhase(98.00f),  NotePhase(110.00f),
    NotePhase(87.31f),  NotePhase(98.00f),  NotePhase(110.00f), NotePhase(164.81f),
};

enum class SfxType : uint8_t { None, Laser, Explosion, PowerUp, Hit, WaveClear };

struct SynthState {
  uint16_t leadPhase = 0;
  uint16_t bassPhase = 0;
  uint16_t leadInc = 0;
  uint16_t bassInc = 0;
  uint16_t stepSamples = 0;
  uint8_t stepIndex = 0;

  SfxType sfx = SfxType::None;
  uint16_t sfxPhase = 0;
  uint16_t sfxInc = 0;
  uint16_t sfxRemain = 0;
  uint16_t lfsr = 0xACE1U;

  uint8_t stage[64];
  uint8_t stagePos = 0;
  uint8_t stageLen = 0;
  uint32_t totalSamples = 0;
  bool muted = false;
};

// ---------------------------------------------------------------------------
// Game Entity Structures
// ---------------------------------------------------------------------------
struct Star {
  int16_t x;
  int16_t y;
  uint8_t speed;
  uint8_t color;
};

struct Bullet {
  int16_t x;
  int16_t y;
  int8_t vy;
  bool active;
  bool enemy;
};

struct Enemy {
  int16_t x;
  int16_t y;
  int8_t vx;
  int8_t vy;
  uint8_t type; // 0=Scout, 1=Cruiser, 2=Meteor
  uint8_t hp;
  uint8_t shootTimer;
  bool active;
};

struct Explosion {
  int16_t x;
  int16_t y;
  uint8_t life;
  bool active;
};

struct PowerUp {
  int16_t x;
  int16_t y;
  bool active;
};

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
I2sAudioHal audio;
Ps2Hal keyboard;
PsxHal psx;

uint8_t stripBuf[StripH * ScreenW];
SynthState synth;

constexpr uint8_t MaxStars = 30;
constexpr uint8_t MaxBullets = 18;
constexpr uint8_t MaxEnemies = 12;
constexpr uint8_t MaxExplosions = 8;

Star stars[MaxStars];
Bullet bullets[MaxBullets];
Enemy enemies[MaxEnemies];
Explosion explosions[MaxExplosions];
PowerUp powerUp = {0, 0, false};

bool audioReady = false;
bool psxReady = false;
PsxState lastPsx = {false, 0, 0, 128, 128, 128, 128};

// Keyboard held state
bool keyLeft = false;
bool keyRight = false;
bool keyUp = false;
bool keyDown = false;
bool keyFire = false;

// Game state
bool demoMode = true;
bool paused = false;
bool gameOver = false;
uint8_t gameOverTimer = 0;

int16_t playerX = (ScreenW - 16) / 2;
int16_t playerY = ScreenH - 26;
uint8_t playerLives = 3;
uint8_t playerInvuln = 0;
uint8_t fireCooldown = 0;
uint8_t doubleShotTimer = 0;
uint32_t score = 0;
uint8_t wave = 1;
uint8_t waveKills = 0;
uint8_t spawnTimer = 10;
uint16_t scrollY = 0;
uint32_t frameCounter = 0;
uint32_t rngState = 0x12345678UL;

// Telemetry
uint32_t statWindowStart = 0;
uint32_t statFrames = 0;
uint32_t statRenderUs = 0;
uint32_t statSpiUs = 0;
uint32_t statSwapUs = 0;
uint32_t displayedFps = 0;
uint32_t lastAudioSamplesReported = 0;

uint32_t xorshift32() {
  uint32_t x = rngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState = x ? x : 0xA5A55A5AUL;
  return rngState;
}

void triggerSfx(SfxType type) {
  if (synth.sfx == SfxType::Explosion && type == SfxType::Laser) {
    return;
  }
  synth.sfx = type;
  synth.sfxPhase = 0;
  switch (type) {
  case SfxType::Laser:
    synth.sfxInc = NotePhase(1100.0f);
    synth.sfxRemain = 620;
    break;
  case SfxType::Explosion:
    synth.sfxInc = 0;
    synth.sfxRemain = 1800;
    break;
  case SfxType::PowerUp:
    synth.sfxInc = NotePhase(523.25f);
    synth.sfxRemain = 1900;
    break;
  case SfxType::Hit:
    synth.sfxInc = NotePhase(260.0f);
    synth.sfxRemain = 1400;
    break;
  case SfxType::WaveClear:
    synth.sfxInc = NotePhase(440.0f);
    synth.sfxRemain = 2400;
    break;
  default:
    synth.sfxRemain = 0;
    break;
  }
}

uint8_t nextSynthSample() {
  if (synth.muted) {
    return 128;
  }

  // Advance step sequencer every 1040 samples (~130 ms @ 8 kHz)
  if (synth.stepSamples == 0) {
    synth.leadInc = pgm_read_word(&LeadNotes[synth.stepIndex]);
    synth.bassInc = pgm_read_word(&BassNotes[synth.stepIndex]);
    synth.stepIndex = static_cast<uint8_t>((synth.stepIndex + 1) & 31);
    synth.stepSamples = 1040;
  }
  --synth.stepSamples;

  int16_t mix = 0;

  // Voice 1: Pulse lead (25% duty cycle) with subtle decay envelope
  if (synth.leadInc != 0) {
    synth.leadPhase = static_cast<uint16_t>(synth.leadPhase + synth.leadInc);
    const int16_t env = (synth.stepSamples > 120) ? 26 : 10;
    mix += (synth.leadPhase < 0x4000U) ? env : -env;
  }

  // Voice 2: Triangle bassline
  if (synth.bassInc != 0) {
    synth.bassPhase = static_cast<uint16_t>(synth.bassPhase + synth.bassInc);
    int16_t tri = static_cast<int16_t>((synth.bassPhase >> 9) & 0x7F);
    if (synth.bassPhase & 0x8000U) {
      tri = static_cast<int16_t>(127 - tri);
    }
    mix += static_cast<int16_t>((tri - 64) / 3);
  }

  // Voice 3: SFX channel
  if (synth.sfxRemain > 0) {
    --synth.sfxRemain;
    if (synth.sfx == SfxType::Laser) {
      synth.sfxPhase = static_cast<uint16_t>(synth.sfxPhase + synth.sfxInc);
      if (synth.sfxInc > 160) {
        synth.sfxInc = static_cast<uint16_t>(synth.sfxInc - 12);
      }
      mix += (synth.sfxPhase & 0x8000U) ? 38 : -38;
    } else if (synth.sfx == SfxType::Explosion) {
      const uint16_t bit = ((synth.lfsr >> 0) ^ (synth.lfsr >> 2) ^
                            (synth.lfsr >> 3) ^ (synth.lfsr >> 5)) & 1U;
      synth.lfsr = static_cast<uint16_t>((synth.lfsr >> 1) | (bit << 15));
      const int16_t amp = static_cast<int16_t>((synth.sfxRemain * 48UL) / 1800UL);
      mix += (synth.lfsr & 1U) ? amp : -amp;
    } else if (synth.sfx == SfxType::PowerUp) {
      synth.sfxPhase = static_cast<uint16_t>(synth.sfxPhase + synth.sfxInc);
      if (synth.sfxRemain == 1250) synth.sfxInc = NotePhase(659.25f);
      if (synth.sfxRemain == 650) synth.sfxInc = NotePhase(783.99f);
      mix += (synth.sfxPhase & 0x8000U) ? 34 : -34;
    } else if (synth.sfx == SfxType::Hit) {
      synth.sfxPhase = static_cast<uint16_t>(synth.sfxPhase + synth.sfxInc);
      if (synth.sfxInc > 80 && (synth.sfxRemain & 7) == 0) {
        synth.sfxInc = static_cast<uint16_t>(synth.sfxInc - 12);
      }
      mix += (synth.sfxPhase & 0x8000U) ? 40 : -40;
    } else if (synth.sfx == SfxType::WaveClear) {
      synth.sfxPhase = static_cast<uint16_t>(synth.sfxPhase + synth.sfxInc);
      if (synth.sfxRemain == 1800) synth.sfxInc = NotePhase(554.37f);
      if (synth.sfxRemain == 1200) synth.sfxInc = NotePhase(659.25f);
      if (synth.sfxRemain == 600) synth.sfxInc = NotePhase(880.00f);
      mix += (synth.sfxPhase & 0x8000U) ? 36 : -36;
    }
    if (synth.sfxRemain == 0) {
      synth.sfx = SfxType::None;
    }
  }

  int16_t sample = static_cast<int16_t>(128 + mix);
  if (sample < 0) sample = 0;
  if (sample > 255) sample = 255;
  return static_cast<uint8_t>(sample);
}

void pumpAudio() {
  if (!audioReady) {
    return;
  }
  for (uint8_t pass = 0; pass < 4; ++pass) {
    if (synth.stagePos >= synth.stageLen) {
      for (uint8_t i = 0; i < sizeof(synth.stage); ++i) {
        synth.stage[i] = nextSynthSample();
      }
      synth.stagePos = 0;
      synth.stageLen = sizeof(synth.stage);
    }
    const uint8_t remaining = static_cast<uint8_t>(synth.stageLen - synth.stagePos);
    const size_t pushed = audio.pushSamples8Bit(synth.stage + synth.stagePos, remaining);
    synth.stagePos = static_cast<uint8_t>(synth.stagePos + pushed);
    synth.totalSamples += static_cast<uint32_t>(pushed);
    if (pushed < remaining) {
      break; // DMA buffer full right now
    }
  }
}

void initStars() {
  for (uint8_t i = 0; i < MaxStars; ++i) {
    stars[i].x = static_cast<int16_t>(xorshift32() % ScreenW);
    stars[i].y = static_cast<int16_t>(HudBottom + (xorshift32() % (ScreenH - HudBottom)));
    stars[i].speed = static_cast<uint8_t>((i & 1) ? 2 : 1);
    stars[i].color = (i % 5 == 0) ? ColCyan : ((i & 1) ? ColWhite : ColGray);
  }
}

void resetGame(bool enterDemo) {
  demoMode = enterDemo;
  paused = false;
  gameOver = false;
  gameOverTimer = 0;
  playerX = (ScreenW - 16) / 2;
  playerY = ScreenH - 26;
  playerLives = 3;
  playerInvuln = 30;
  fireCooldown = 0;
  doubleShotTimer = 0;
  score = 0;
  wave = 1;
  waveKills = 0;
  spawnTimer = 8;
  memset(bullets, 0, sizeof(bullets));
  memset(enemies, 0, sizeof(enemies));
  memset(explosions, 0, sizeof(explosions));
  powerUp.active = false;
}

void spawnBullet(int16_t x, int16_t y, int8_t vy, bool enemy) {
  for (uint8_t i = 0; i < MaxBullets; ++i) {
    if (!bullets[i].active) {
      bullets[i] = {x, y, vy, true, enemy};
      return;
    }
  }
}

void spawnExplosion(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < MaxExplosions; ++i) {
    if (!explosions[i].active) {
      explosions[i] = {x, y, 10, true};
      return;
    }
  }
}

void spawnEnemy() {
  for (uint8_t i = 0; i < MaxEnemies; ++i) {
    if (!enemies[i].active) {
      const uint8_t roll = static_cast<uint8_t>(xorshift32() % 100);
      uint8_t type = 0;
      uint8_t hp = 1;
      int8_t vy = 2;
      int8_t vx = 0;
      if (roll >= 72) {
        type = 2; // Meteor
        hp = 3;
        vy = 2;
        vx = (xorshift32() & 1) ? 1 : -1;
      } else if (roll >= 42 || wave >= 3) {
        type = 1; // Cruiser
        hp = 2;
        vy = 1;
        vx = (xorshift32() & 1) ? 2 : -2;
      } else {
        type = 0; // Scout
        hp = 1;
        vy = 2;
        vx = static_cast<int8_t>((xorshift32() % 3) - 1);
      }
      enemies[i].x = static_cast<int16_t>(8 + (xorshift32() % (ScreenW - 32)));
      enemies[i].y = HudBottom - 14;
      enemies[i].vx = vx;
      enemies[i].vy = vy;
      enemies[i].type = type;
      enemies[i].hp = hp;
      enemies[i].shootTimer = static_cast<uint8_t>(22 + (xorshift32() % 35));
      enemies[i].active = true;
      return;
    }
  }
}

void handleInputs() {
  Ps2KeyEvent ev;
  while (keyboard.readKey(ev)) {
    const uint8_t code = ev.scancode;
    const bool down = ev.pressed;

    if (!ev.extended) {
      if (code == 0x1D) { // W
        keyUp = down;
        if (down && demoMode) resetGame(false);
      } else if (code == 0x1B) { // S
        keyDown = down;
        if (down && demoMode) resetGame(false);
      } else if (code == 0x1C) { // A
        keyLeft = down;
        if (down && demoMode) resetGame(false);
      } else if (code == 0x23) { // D
        keyRight = down;
        if (down && demoMode) resetGame(false);
      } else if (code == 0x29 || code == 0x1A || code == 0x5A) { // Space / Z / Enter
        keyFire = down;
        if (down && (demoMode || gameOver)) resetGame(false);
      } else if (down && code == 0x4D) { // P = Pause
        paused = !paused;
      } else if (down && code == 0x3A) { // M = Mute
        synth.muted = !synth.muted;
      } else if (down && code == 0x2D) { // R = Restart
        resetGame(false);
      } else if (down && code == 0x21) { // C = return to Demo AI
        resetGame(true);
      } else if (down && (code == 0x07 || code == 0x44)) { // F12 or O = Universal OTA
        audio.end();
        OtaHal::runOtaPortal(video, keyboard);
      }
    } else {
      if (code == 0x75) { keyUp = down; if (down && demoMode) resetGame(false); }
      if (code == 0x72) { keyDown = down; if (down && demoMode) resetGame(false); }
      if (code == 0x6B) { keyLeft = down; if (down && demoMode) resetGame(false); }
      if (code == 0x74) { keyRight = down; if (down && demoMode) resetGame(false); }
    }
  }

  static uint16_t prevPsxButtons = 0;
  if (psxReady) {
    PsxState st;
    if (psx.poll(st)) {
      lastPsx = st;
      const uint16_t newlyPressed = static_cast<uint16_t>(st.buttons & ~prevPsxButtons);
      if (newlyPressed & PsxStart) {
        if (demoMode || gameOver) resetGame(false);
        else paused = !paused;
      }
      if (newlyPressed & PsxSelect) {
        synth.muted = !synth.muted;
      }
      if (demoMode && (newlyPressed & (PsxUp | PsxDown | PsxLeft | PsxRight | PsxCross | PsxCircle))) {
        resetGame(false);
      }
      prevPsxButtons = st.buttons;
    } else {
      lastPsx.connected = false;
      prevPsxButtons = 0;
    }
  }
}

void updateGame() {
  ++frameCounter;
  scrollY = static_cast<uint16_t>((scrollY + 1) & 15);

  for (uint8_t i = 0; i < MaxStars; ++i) {
    stars[i].y = static_cast<int16_t>(stars[i].y + stars[i].speed);
    if (stars[i].y >= ScreenH) {
      stars[i].y = HudBottom;
      stars[i].x = static_cast<int16_t>(xorshift32() % ScreenW);
    }
  }

  if (paused) {
    return;
  }

  if (gameOver) {
    if (gameOverTimer > 0) {
      --gameOverTimer;
    } else {
      resetGame(true); // Return to live attract demo
    }
    return;
  }

  // Player control (Demo AI vs PS/2 + PSX)
  int8_t moveX = 0;
  int8_t moveY = 0;
  bool wantsFire = false;

  if (demoMode) {
    // Autonomous demo pilot: chase nearest enemy column and dodge incoming bullets
    int16_t targetX = static_cast<int16_t>(ScreenW / 2 - 8);
    int16_t bestY = -1;
    for (uint8_t i = 0; i < MaxEnemies; ++i) {
      if (enemies[i].active && enemies[i].y > bestY) {
        bestY = enemies[i].y;
        targetX = enemies[i].x;
      }
    }
    for (uint8_t i = 0; i < MaxBullets; ++i) {
      if (bullets[i].active && bullets[i].enemy &&
          bullets[i].y > playerY - 46 && bullets[i].y < playerY + 12) {
        const int16_t dx = bullets[i].x - (playerX + 8);
        if (dx > -18 && dx < 18) {
          targetX = (playerX > ScreenW / 2) ? (playerX - 30) : (playerX + 30);
          break;
        }
      }
    }
    if (targetX < playerX - 3) moveX = -3;
    else if (targetX > playerX + 3) moveX = 3;
    const int16_t desiredY = ScreenH - 28 + static_cast<int16_t>((frameCounter >> 3) & 7);
    if (playerY < desiredY - 2) moveY = 2;
    else if (playerY > desiredY + 2) moveY = -2;
    wantsFire = true;
  } else {
    if (keyLeft || (lastPsx.connected && (lastPsx.buttons & PsxLeft))) moveX -= 3;
    if (keyRight || (lastPsx.connected && (lastPsx.buttons & PsxRight))) moveX += 3;
    if (keyUp || (lastPsx.connected && (lastPsx.buttons & PsxUp))) moveY -= 3;
    if (keyDown || (lastPsx.connected && (lastPsx.buttons & PsxDown))) moveY += 3;
    wantsFire = keyFire || (lastPsx.connected && (lastPsx.buttons & (PsxCross | PsxCircle | PsxSquare | PsxTriangle)));
  }

  playerX = static_cast<int16_t>(playerX + moveX);
  playerY = static_cast<int16_t>(playerY + moveY);
  if (playerX < 2) playerX = 2;
  if (playerX > ScreenW - 18) playerX = ScreenW - 18;
  if (playerY < HudBottom + 18) playerY = HudBottom + 18;
  if (playerY > ScreenH - 18) playerY = ScreenH - 18;

  if (playerInvuln > 0) --playerInvuln;
  if (doubleShotTimer > 0) --doubleShotTimer;
  if (fireCooldown > 0) --fireCooldown;

  if (wantsFire && fireCooldown == 0) {
    if (doubleShotTimer > 0) {
      spawnBullet(playerX + 3, playerY - 2, -6, false);
      spawnBullet(playerX + 11, playerY - 2, -6, false);
    } else {
      spawnBullet(playerX + 7, playerY - 3, -6, false);
    }
    fireCooldown = demoMode ? 8 : 6;
    triggerSfx(SfxType::Laser);
  }

  // Spawn enemies scaled by wave
  if (spawnTimer > 0) {
    --spawnTimer;
  } else {
    spawnEnemy();
    const uint8_t minDelay = (wave >= 5) ? 10 : static_cast<uint8_t>(26 - wave * 3);
    spawnTimer = static_cast<uint8_t>(minDelay + (xorshift32() % 14));
  }

  // Update bullets
  for (uint8_t i = 0; i < MaxBullets; ++i) {
    if (!bullets[i].active) continue;
    bullets[i].y = static_cast<int16_t>(bullets[i].y + bullets[i].vy);
    if (bullets[i].y < HudBottom - 4 || bullets[i].y >= ScreenH + 4) {
      bullets[i].active = false;
    }
  }

  // Update enemies & enemy firing
  for (uint8_t i = 0; i < MaxEnemies; ++i) {
    Enemy& e = enemies[i];
    if (!e.active) continue;
    e.x = static_cast<int16_t>(e.x + e.vx);
    e.y = static_cast<int16_t>(e.y + e.vy);
    if (e.x < 2) { e.x = 2; e.vx = static_cast<int8_t>(-e.vx); }
    if (e.x > ScreenW - 18) { e.x = ScreenW - 18; e.vx = static_cast<int8_t>(-e.vx); }
    if (e.y > ScreenH + 4) {
      e.active = false;
      continue;
    }
    if (e.type != 2) {
      if (e.shootTimer > 0) {
        --e.shootTimer;
      } else {
        spawnBullet(e.x + 7, e.y + 12, 3, true);
        e.shootTimer = static_cast<uint8_t>(38 + (xorshift32() % 35));
      }
    }
  }

  // Update explosions
  for (uint8_t i = 0; i < MaxExplosions; ++i) {
    if (!explosions[i].active) continue;
    if (explosions[i].life > 0) --explosions[i].life;
    else explosions[i].active = false;
  }

  // Update power-up
  if (powerUp.active) {
    powerUp.y = static_cast<int16_t>(powerUp.y + 2);
    if (powerUp.y >= ScreenH) {
      powerUp.active = false;
    } else if (powerUp.x + 8 > playerX && powerUp.x < playerX + 16 &&
               powerUp.y + 8 > playerY && powerUp.y < playerY + 16) {
      powerUp.active = false;
      doubleShotTimer = 220;
      score += 250;
      triggerSfx(SfxType::PowerUp);
    }
  }

  // Collisions: player bullets vs enemies
  for (uint8_t b = 0; b < MaxBullets; ++b) {
    if (!bullets[b].active || bullets[b].enemy) continue;
    for (uint8_t e = 0; e < MaxEnemies; ++e) {
      if (!enemies[e].active) continue;
      if (bullets[b].x + 2 > enemies[e].x && bullets[b].x < enemies[e].x + 15 &&
          bullets[b].y + 5 > enemies[e].y && bullets[b].y < enemies[e].y + 13) {
        bullets[b].active = false;
        if (enemies[e].hp > 1) {
          --enemies[e].hp;
          score += 25;
        } else {
          enemies[e].active = false;
          spawnExplosion(enemies[e].x, enemies[e].y);
          triggerSfx(SfxType::Explosion);
          score += (enemies[e].type == 1) ? 150 : ((enemies[e].type == 2) ? 100 : 75);
          ++waveKills;
          if (!powerUp.active && (xorshift32() % 9) == 0) {
            powerUp = {static_cast<int16_t>(enemies[e].x + 4), enemies[e].y, true};
          }
          if (waveKills >= 12) {
            waveKills = 0;
            ++wave;
            triggerSfx(SfxType::WaveClear);
          }
        }
        break;
      }
    }
  }

  // Collisions: enemy bullets & enemies vs player
  if (playerInvuln == 0) {
    bool hit = false;
    for (uint8_t b = 0; b < MaxBullets; ++b) {
      if (!bullets[b].active || !bullets[b].enemy) continue;
      if (bullets[b].x + 2 > playerX + 3 && bullets[b].x < playerX + 13 &&
          bullets[b].y + 4 > playerY + 3 && bullets[b].y < playerY + 13) {
        bullets[b].active = false;
        hit = true;
        break;
      }
    }
    if (!hit) {
      for (uint8_t e = 0; e < MaxEnemies; ++e) {
        if (!enemies[e].active) continue;
        if (enemies[e].x + 13 > playerX + 3 && enemies[e].x + 3 < playerX + 13 &&
            enemies[e].y + 12 > playerY + 3 && enemies[e].y + 3 < playerY + 13) {
          enemies[e].active = false;
          spawnExplosion(enemies[e].x, enemies[e].y);
          hit = true;
          break;
        }
      }
    }
    if (hit) {
      spawnExplosion(playerX, playerY);
      triggerSfx(SfxType::Hit);
      playerInvuln = 45;
      if (!demoMode) {
        if (playerLives > 1) {
          --playerLives;
        } else {
          playerLives = 0;
          gameOver = true;
          gameOverTimer = 90;
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Strip-Buffered Rendering Helpers (16x256 RAM strip)
// ---------------------------------------------------------------------------
void blitSprite4BitToStrip(int16_t sx, int16_t sy, uint16_t stripY,
                           const uint8_t* spriteData, uint8_t size) {
  if (sy + size <= static_cast<int16_t>(stripY) ||
      sy >= static_cast<int16_t>(stripY + StripH)) {
    return;
  }
  const uint8_t rowBytes = static_cast<uint8_t>(size / 2);
  for (uint8_t r = 0; r < size; ++r) {
    const int16_t wy = static_cast<int16_t>(sy + r);
    if (wy < static_cast<int16_t>(stripY) || wy >= static_cast<int16_t>(stripY + StripH)) {
      continue;
    }
    uint8_t* dstRow = stripBuf + static_cast<uint32_t>(wy - stripY) * ScreenW;
    const uint8_t* srcRow = spriteData + static_cast<uint32_t>(r) * rowBytes;
    for (uint8_t c = 0; c < rowBytes; ++c) {
      const uint8_t packed = pgm_read_byte(srcRow + c);
      const uint8_t leftIdx = static_cast<uint8_t>(packed >> 4);
      const uint8_t rightIdx = static_cast<uint8_t>(packed & 0x0F);
      const int16_t px0 = static_cast<int16_t>(sx + c * 2);
      const int16_t px1 = static_cast<int16_t>(px0 + 1);
      if (leftIdx != 0 && px0 >= 0 && px0 < ScreenW) {
        dstRow[px0] = pgm_read_byte(&SpritePalette[leftIdx]);
      }
      if (rightIdx != 0 && px1 >= 0 && px1 < ScreenW) {
        dstRow[px1] = pgm_read_byte(&SpritePalette[rightIdx]);
      }
    }
  }
}

void drawFilledRectToStrip(int16_t x, int16_t y, int16_t w, int16_t h,
                           uint8_t color, uint16_t stripY) {
  int16_t y0 = y < static_cast<int16_t>(stripY) ? static_cast<int16_t>(stripY) : y;
  int16_t y1 = (y + h) > static_cast<int16_t>(stripY + StripH)
                   ? static_cast<int16_t>(stripY + StripH)
                   : static_cast<int16_t>(y + h);
  if (y0 >= y1) return;
  int16_t x0 = x < 0 ? 0 : x;
  int16_t x1 = (x + w) > ScreenW ? ScreenW : static_cast<int16_t>(x + w);
  if (x0 >= x1) return;
  for (int16_t wy = y0; wy < y1; ++wy) {
    memset(stripBuf + static_cast<uint32_t>(wy - stripY) * ScreenW + x0, color,
           static_cast<size_t>(x1 - x0));
  }
}

void drawExplosionToStrip(const Explosion& ex, uint16_t stripY) {
  const int16_t cx = static_cast<int16_t>(ex.x + 8);
  const int16_t cy = static_cast<int16_t>(ex.y + 8);
  const int16_t radius = static_cast<int16_t>(11 - ex.life);
  const uint8_t color = (ex.life > 6) ? ColWhite : ((ex.life > 3) ? ColYellow : ColRed);
  const int16_t pts[8][2] = {
      {cx - radius, cy}, {cx + radius, cy},
      {cx, cy - radius}, {cx, cy + radius},
      {cx - radius / 2, cy - radius / 2}, {cx + radius / 2, cy - radius / 2},
      {cx - radius / 2, cy + radius / 2}, {cx + radius / 2, cy + radius / 2},
  };
  for (uint8_t i = 0; i < 8; ++i) {
    drawFilledRectToStrip(pts[i][0] - 1, pts[i][1] - 1, 3, 3, color, stripY);
  }
}

void renderHudStrip() {
  memset(stripBuf, ColDarkBlue, sizeof(stripBuf));
  memset(stripBuf + 15 * ScreenW, ColCyan, ScreenW);

  char line1[44];
  char line2[44];
  snprintf(line1, sizeof(line1), "SC:%05lu WV:%u LV:%u",
           static_cast<unsigned long>(score), wave, playerLives);
  const char* modeLabel = demoMode ? "DEMO" : (lastPsx.connected ? "PSX" : "PS2");
  snprintf(line2, sizeof(line2), "ASTRO FPS:%02lu %s%s",
           static_cast<unsigned long>(displayedFps), modeLabel,
           synth.muted ? " MUTE" : "");
  drawTextToBuffer(stripBuf, ScreenW, StripH, 4, 1, line1, ColWhite, ColDarkBlue);
  drawTextToBuffer(stripBuf, ScreenW, StripH, 4, 8, line2, ColYellow, ColDarkBlue);
}

void renderPlayfieldStrip(uint16_t stripY) {
  memset(stripBuf, ColBlack, sizeof(stripBuf));

  // Subtle scrolling 16x16 space grid tilemap
  for (uint16_t r = 0; r < StripH; ++r) {
    const uint16_t wy = static_cast<uint16_t>(stripY + r);
    const uint16_t tileRow = static_cast<uint16_t>((wy - scrollY) & 15);
    const uint16_t mask = pgm_read_word(&BgTileMask[tileRow]);
    if (mask != 0) {
      uint8_t* dst = stripBuf + static_cast<uint32_t>(r) * ScreenW;
      for (uint16_t tx = 0; tx < ScreenW; tx += 16) {
        if (mask & 0x8000U) dst[tx] = ColDarkBlue;
        if (mask & 0x0010U) dst[tx + 11] = ColDarkBlue;
      }
    }
  }

  // Parallax starfield
  for (uint8_t i = 0; i < MaxStars; ++i) {
    if (stars[i].y >= static_cast<int16_t>(stripY) &&
        stars[i].y < static_cast<int16_t>(stripY + StripH)) {
      stripBuf[static_cast<uint32_t>(stars[i].y - stripY) * ScreenW + stars[i].x] =
          stars[i].color;
    }
  }

  // Power-up
  if (powerUp.active) {
    blitSprite4BitToStrip(powerUp.x, powerUp.y, stripY, SpritePowerUp, 8);
  }

  // Enemies
  for (uint8_t i = 0; i < MaxEnemies; ++i) {
    if (!enemies[i].active) continue;
    const uint8_t* spr = (enemies[i].type == 0)
                             ? SpriteScout
                             : ((enemies[i].type == 1) ? SpriteCruiser : SpriteMeteor);
    blitSprite4BitToStrip(enemies[i].x, enemies[i].y, stripY, spr, 16);
  }

  // Player ship (blink during invulnerability)
  if (!gameOver && (playerInvuln == 0 || (frameCounter & 2) == 0)) {
    blitSprite4BitToStrip(playerX, playerY, stripY, SpritePlayer, 16);
  }

  // Bullets
  for (uint8_t i = 0; i < MaxBullets; ++i) {
    if (!bullets[i].active) continue;
    drawFilledRectToStrip(bullets[i].x, bullets[i].y, 2, bullets[i].enemy ? 4 : 5,
                          bullets[i].enemy ? ColRed : ColGreen, stripY);
  }

  // Explosions
  for (uint8_t i = 0; i < MaxExplosions; ++i) {
    if (explosions[i].active) {
      drawExplosionToStrip(explosions[i], stripY);
    }
  }

  // Overlays (center banner)
  if (paused && stripY == 80) {
    drawTextToBuffer(stripBuf, ScreenW, StripH, 86, 4, " PAUSED ", ColYellow, ColBlue);
  } else if (gameOver && stripY == 80) {
    drawTextToBuffer(stripBuf, ScreenW, StripH, 74, 4, " GAME OVER ", ColWhite, ColRed);
  } else if (demoMode && stripY == 160 && (frameCounter & 16) != 0) {
    drawTextToBuffer(stripBuf, ScreenW, StripH, 34, 4, "PRESS SPACE / START TO PLAY",
                     ColCyan, ColBlack);
  }
}

} // namespace

void setup() {
  Serial.begin(115200);
  delay(80);
  Serial.println();

  const bool videoReady = video.begin(VIDEO_STD_PAL != 0);
  if (videoReady) {
    video.setSpiClockHz(SpiClockHz);
  }
  audioReady = audio.begin(AudioSampleRate);
  keyboard.begin();
  psxReady = videoReady && psx.begin(video);

  initStars();
  resetGame(true);
  statWindowStart = millis();

  Serial.printf("[GAME] ASTRO ENGINE boot video=%s spi=14.0MHz devid=0x%04X i2s=%s psx=%s heap=%lu\n",
                videoReady ? "OK" : "FAIL",
                video.deviceId(),
                audioReady ? "OK" : "FAIL",
                psxReady ? "OK" : "NO",
                static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
  const uint32_t frameStartUs = micros();
  pumpAudio();
  handleInputs();
  updateGame();

  uint32_t frameRenderUs = 0;
  uint32_t frameSpiUs = 0;

  for (uint16_t s = 0; s < StripCount; ++s) {
    const uint16_t stripY = static_cast<uint16_t>(s * StripH);
    pumpAudio();
    const uint32_t t0 = micros();
    if (s == 0) {
      renderHudStrip();
    } else {
      renderPlayfieldStrip(stripY);
    }
    const uint32_t t1 = micros();
    video.writeScanlineBlock(stripY, StripH, stripBuf);
    const uint32_t t2 = micros();
    frameRenderUs += (t1 - t0);
    frameSpiUs += (t2 - t1);
    pumpAudio();
  }

  const uint32_t tSwap0 = micros();
  video.swapBuffers();
  const uint32_t tSwap1 = micros();
  pumpAudio();

#ifdef GAME_CAPTURE_FRAME
  if (frameCounter == 140) {
    audio.end();
    Serial.println();
    Serial.print("@@FB256X192@@");
    for (uint16_t s = 0; s < StripCount; ++s) {
      const uint16_t stripY = static_cast<uint16_t>(s * StripH);
      if (s == 0) {
        renderHudStrip();
      } else {
        renderPlayfieldStrip(stripY);
      }
      Serial.write(stripBuf, sizeof(stripBuf));
      yield();
    }
    Serial.println("@@FBEND@@");
    Serial.flush();
    while (true) {
      yield();
    }
  }
#endif

  ++statFrames;
  statRenderUs += frameRenderUs;
  statSpiUs += frameSpiUs;
  statSwapUs += (tSwap1 - tSwap0);

  const uint32_t nowMs = millis();
  if (nowMs - statWindowStart >= 2000UL) {
    const uint32_t elapsedMs = nowMs - statWindowStart;
    displayedFps = (statFrames * 1000UL + elapsedMs / 2) / elapsedMs;
    const uint32_t avgRender = statFrames ? (statRenderUs / statFrames) : 0;
    const uint32_t avgSpi = statFrames ? (statSpiUs / statFrames) : 0;
    const uint32_t avgSwap = statFrames ? (statSwapUs / statFrames) : 0;
    const uint32_t audioDelta = synth.totalSamples - lastAudioSamplesReported;
    lastAudioSamplesReported = synth.totalSamples;

    Serial.printf("[GAME] mode=%s fps=%lu render_us=%lu spi_us=%lu swap_us=%lu audio_samples=%lu score=%lu wave=%u heap=%lu frag=%u%%\n",
                  demoMode ? "DEMO" : "PLAY",
                  static_cast<unsigned long>(displayedFps),
                  static_cast<unsigned long>(avgRender),
                  static_cast<unsigned long>(avgSpi),
                  static_cast<unsigned long>(avgSwap),
                  static_cast<unsigned long>(audioDelta),
                  static_cast<unsigned long>(score),
                  wave,
                  static_cast<unsigned long>(ESP.getFreeHeap()),
                  ESP.getHeapFragmentation());

    statWindowStart = nowMs;
    statFrames = 0;
    statRenderUs = 0;
    statSpiUs = 0;
    statSwapUs = 0;
  }

  (void)frameStartUs;
  yield();
}
