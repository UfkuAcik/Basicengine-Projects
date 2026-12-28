# Retro Game Engine (`retro_game`) — ASTRO ENGINE

A double-buffered `256 × 192` arcade space shooter and 3-voice chiptune synthesizer built on the shared [`lib/basicengine_hal/`](../../lib/basicengine_hal/) library for **BASIC Engine Rev.2** (`ESP-12F` @ `160 MHz` + `VS23S010D-L` @ `14.0 MHz` SPI + 5-bit I2S DMA audio).

<p align="center">
  <img src="../../docs/images/retro_game_screenshot.png" alt="ASTRO ENGINE live hardware framebuffer capture" width="520" />
</p>

## Features

- **Strip-Buffered Double-Buffered Renderer (`4 KB` RAM):** Composites 12 horizontal `16 × 256` strips in RAM and streams each via `writeScanlineBlock()` with VBlank `swapBuffers()` for tear-free motion without allocating a `48 KB` framebuffer.
- **PROGMEM Tilemap & 4-Bit Sprite Blitter:** Scrolling `16 × 16` deep-space grid tiles, 2-layer parallax starfield, transparent-keyed `16 × 16` player/enemy/asteroid sprites, `8 × 8` power-ups, lasers, and multi-stage explosions.
- **3-Voice Real-Time `8 kHz` Chiptune Synth:** Non-blocking pulse lead melody + triangle bassline + swept/LFSR SFX (laser, explosion, power-up, wave clear, hit) pumped before and after every strip so DMA never underruns.
- **Autonomous Attract/Demo Mode:** Launches directly into a live AI-piloted gameplay demo; pressing any movement/fire input switches immediately to player mode.
- **Dual Input Support:** Works simultaneously with a **PS/2 keyboard (`J8`)** and a **Sony PS1/PS2 controller (`J17`)** polled over `VS23S010` `PIO4–PIO7`.

## Controls

<div align="center">

| Action | PS/2 Keyboard (`J8`) | PSX Controller (`J17`) |
| --- | :---: | :---: |
| Move Ship | `W` `A` `S` `D` or Arrow Keys | D-Pad |
| Fire / Start Game | `Space`, `Z`, or `Enter` | `Cross`, `Circle`, `Square`, or `Triangle` |
| Pause / Resume | `P` | `Start` |
| Mute / Unmute Audio | `M` | `Select` |
| Restart Game | `R` | `Start` (on Game Over) |
| Return to Demo AI | `C` | — |
| Enter OTA & MicroSD Launcher | `F12` or `O` | — |

</div>

## Serial Telemetry (`115200` baud)

Prints a boot summary line followed by live performance metrics every 2 seconds:

```text
[GAME] ASTRO ENGINE boot video=OK spi=14.0MHz devid=0x2B00 i2s=OK psx=OK heap=...
[GAME] mode=DEMO fps=.. render_us=.... spi_us=.... swap_us=.... audio_samples=..... score=... wave=1 heap=..... frag=..%
```

## Build & Flash

From the repository root:

```powershell
pio run -e retro_game
pio run -e retro_game --target upload --upload-port COM7
pio device monitor -e retro_game
```
