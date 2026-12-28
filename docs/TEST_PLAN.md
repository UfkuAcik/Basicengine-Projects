# BASIC Engine Projects — End-to-End Test Plan

Comprehensive post-milestone verification plan for the **BASIC Engine Rev.2** board (`ESP-12F` @ `160 MHz`, `VS23S010D-L`, 5-bit I2S PWM audio, shared-HSPI MicroSD, PS/2 keyboard, `PCF8575` I²C expander, and `PSX` port) covering every firmware environment and desktop tool in this monorepo.

---

## 1. Test Environment & Pre-Flight Safety Checklist

Complete these physical checks before powering or flashing the board:

- [ ] **FTDI Logic Level:** Confirm the FT232RL jumper is set to **3.3 V** (never 5 V).
- [ ] **External 5 V Supply:** Power the BASIC Engine via Micro-USB **`J9`** (or `5 V` on `J4`); leave FTDI `VCC` and `CTS` disconnected.
- [ ] **UART Wiring (`J3` / `J10`):** Verify `DTR→DTR`, `RX→RX`, `TX→TX`, `GND→GND`, `J10 RTS→RTS` per [`README.md`](../README.md#ftdi-programming-wiring).
- [ ] **Critical Rev.2 Errata:** Confirm `R6 = 75 Ω` (not `22R`), `C3`/`C4 = 56 pF` C0G/NP0, and `Y1 = 3.579545 MHz` (for default NTSC mode).
- [ ] **A/V Output:** Yellow RCA (`J5` composite video) and red RCA (`J7` mono audio) connected to the TV/monitor.
- [ ] **Peripherals:** PS/2 keyboard connected to `J8`; FAT32-formatted compliant MicroSD card seated in `J1` (see shared-SPI note below); optional Sony PS1/PS2 controller on `J17`.
- [ ] **Cold Reset Note (FTDI Back-Powering):** When validating cold MicroSD power-up, remember that a plugged-in FTDI adapter can partially back-power the rail across `GPIO` protection diodes. For a true power cycle, unplug **both** `J9` USB and the FTDI USB header for 5 seconds.

> [!NOTE]
> **Known MicroSD Compatibility Note:** Certain older SD card controllers do not fully release `MISO` on `CS = HIGH` after shared-HSPI traffic (`VS23S010` writes), even with `GPIO12` pull-up enabled and 64 trailing `0xFF` clocks. Always validate `bench_suite` MicroSD tests with a compliant FAT32 card.

---

## 2. Suite 1 — Automated PC & Build Regression Checks

Run from the repository root with Python 3 and PlatformIO Core installed:

<div align="center">

| ID | Check | Command / Action | Expected Pass Criteria | Status |
| :---: | --- | --- | --- | :---: |
| `PC-01` | Multi-env firmware build | `pio run -e ota_launcher -e wifi_tv -e hw_test -e bench_suite -e retro_game -e tv_terminal` | All 6 environments build with `0` errors; RAM `< 80%`, Flash `< 80%` | [ ] |
| `PC-02` | `wifi_tv` Python unit test | `python projects/wifi_tv/pc_streamer/test_streamer.py` | `575/575` RLE round-trip cases exact match; CIELAB LUT builds cleanly | [ ] |
| `PC-03` | Repo integrity check | Python syntax check + Markdown relative link check + zero unintended non-English strings | `0` syntax errors, `0` broken links/images, `0` stray strings | [ ] |
| `PC-04` | Secret / artifact hygiene | `git status --short` | `wifi_config.h`, `.gui_state.json`, `*.npy`, `.pio/` are never staged | [ ] |

</div>

---

## 3. Suite 2 — Hardware Bring-Up (`hw_test`)

Flash: `pio run -e hw_test --target upload --upload-port COM7`

<div align="center">

| ID | Subsystem | Procedure | Expected Pass Criteria | Status |
| :---: | --- | --- | --- | :---: |
| `HW-01` | Boot & `VS23S010` ID | Open `115200` baud serial monitor and reset (`SW1`) | `DEVID = 0x2B00` reported; NTSC image locks cleanly on TV without rolling | [ ] |
| `HW-02` | Video Patterns | Step through interactive color bars, grayscale ramp, and moving scanline modes | Distinct vivid bars, smooth ramp, no horizontal tearing or color bleed | [ ] |
| `HW-03` | 5-Bit I2S Audio | Trigger sine tone, frequency sweep, and silence modes | Clean audible tone/sweep on RCA `J7`; zero hum/buzz in silence mode | [ ] |
| `HW-04` | MicroSD CRC32 | Run `64 KB` write/read/CRC32 test over shared HSPI | Mount succeeds, readback CRC32 matches written pattern, zero errors | [ ] |
| `HW-05` | PS/2 Keyboard (`J8`) | Press alphanumeric, Shift, Enter, Backspace, and Arrow keys | Make/break scancodes and decoded ASCII match pressed keys | [ ] |

</div>

---

## 4. Suite 3 — Baseline Benchmark Acceptance (`bench_suite`)

Flash: `pio run -e bench_suite --target upload --upload-port COM7`

Reference values below were recorded on the assembled Rev.2 hardware at `160 MHz`:

<div align="center">

| ID | Benchmark | Reference Baseline | Acceptance Threshold | Status |
| :---: | --- | :---: | :---: | :---: |
| `BM-01` | CPU Integer Throughput | `31.9 MOPS` | `>= 30.0 MOPS` | [ ] |
| `BM-02` | CRC32 Software Hash | `1,657 KB/s` | `>= 1,600 KB/s` | [ ] |
| `BM-03` | Mandelbrot Render | `65–66 ms` | `<= 75 ms` | [ ] |
| `BM-04` | `VS23S010` SPI Clock Sweep | `14.0 MHz` solid, `18.0 MHz` marginal | `11.0` & `14.0 MHz` both `PASS` (`0` errors) | [ ] |
| `BM-05` | MicroSD `10 MHz` Shared HSPI | `187–429 KB/s` W, `473–497 KB/s` R | `PASS` on boot, on `R` re-run, and after `SW1` warm reset | [ ] |
| `BM-06` | `PCF8575` (`0x20`) I²C Speed | `~2,422 / 10,305 reads/s` (`100/400 kHz`) | Probe `OK`, `>= 2,000` (`100 kHz`) & `>= 9,000` (`400 kHz`) | [ ] |
| `BM-07` | `PSX` Port (`J17`) | Detected when pad attached | Clean poll without corrupting video or crashing | [ ] |
| `BM-08` | Heap Health | `~38 KB` free, `0%` frag | `>= 30 KB` free, `<= 5%` fragmentation | [ ] |

</div>

---

## 5. Suite 4 — Wi-Fi TV Streamer v1.0 (`wifi_tv`)

Flash: `pio run -e wifi_tv --target upload --upload-port COM7` (after creating local `projects/wifi_tv/src/wifi_config.h`).

<div align="center">

| ID | Feature | Procedure | Expected Pass Criteria | Status |
| :---: | --- | --- | --- | :---: |
| `TV-01` | Boot & Heap Budget | Check `115200` baud serial output after boot | `>= 28 KB` free heap, `< 10%` frag, TCP `:5000`, UDP `:5001`/`:5002`, HTTP `:80` up | [ ] |
| `TV-02` | SoftAP & Web Portal | Connect to `BasicEngine-TV` (`192.168.4.1`, pass `basicengine`); open HTTP `:80` | Settings page loads; changing HUD/SPI/PAL-NTSC persists in EEPROM across reboot | [ ] |
| `TV-03` | STA, mDNS & Discovery | Join LAN, click **Discover** in `gui.py` (or ping `basicengine.local`) | Board IP auto-fills via UDP `:5002` `BE_DISCOVER`; `Web UI` button opens portal | [ ] |
| `TV-04` | Video File Streaming & Seek | Stream a 60 s MP4 at `15–18 FPS` (`Vivid Cinema`), drag timeline slider and single-click to seek | Smooth playback, snappy in-process seek without TCP reconnect, zero header flash | [ ] |
| `TV-05` | Live Desktop (`mss`) | Switch to `Live Desktop` at `15–20 FPS`; drag windows across screen | Low latency updates, stale frames dropped cleanly, no backlog runaway | [ ] |
| `TV-06` | Live Video/Audio Tuning | While streaming, switch Presets, Dither slider, CIELAB LUT, Audio mute/filter, and FPS | Changes apply live on the next frame (or in-process media restart) without stopping stream | [ ] |
| `TV-07` | Runtime Live Controls | Toggle `TV HUD`, switch `Ready` / `Bars` / `Grid`, cycle `11 / 14 / 18 MHz` SPI | TV reacts within `< 1 s` without reconnecting or rebooting | [ ] |
| `TV-08` | Audio Sync & Concealment | Stream video with speech/music; observe `adrop` / `agap` telemetry | Clear A/V sync; brief packet loss fades smoothly without harsh pops | [ ] |
| `TV-09` | GUI Sparklines & Export | Observe all 4 `tk.Canvas` sparklines for 30 s; click `Export CSV` & `Export JSON` | Curves update live every `500 ms`; exported files parse cleanly with timestamps | [ ] |
| `TV-10` | Input Forwarding | Press PS/2 keys and PSX buttons during active stream | Events arrive in `gui.py` over UDP `:5002` and appear in telemetry log | [ ] |
| `TV-11` | Universal Wireless OTA & SD Launcher | Flash `ota_launcher` once via FTDI; copy `/fw/*.bin` pack to SD; test `1–9` offline SD flash, Web `/` Save-to-SD upload, and `ArduinoOTA` (`F12` in any project) | TV shows progress bar; board switches cleanly between all 6 firmwares without FTDI | [ ] |

</div>

---

## 6. Suite 5 — Retro Game Engine (`retro_game`)

Flash: `pio run -e retro_game --target upload --upload-port COM7`

<div align="center">

| ID | Test Case | Procedure | Expected Pass Criteria | Status |
| :---: | --- | --- | --- | :---: |
| `GM-01` | Boot & Telemetry | Capture 10 s of `115200` baud serial telemetry after reset | `video=OK`, `devid=0x2B00`, `i2s=OK`, steady FPS (`>= 18 FPS`), healthy heap & low frag | [ ] |
| `GM-02` | Attract / Demo Mode | Observe TV for 60 s without touching any controls | AI ship tracks enemies, dodges bullets, fires, scores, and respawns cleanly | [ ] |
| `GM-03` | PS/2 Gameplay Controls | Press `Space`/`Enter` to start; test `WASD`/Arrows, `P` pause, `M` mute, `R` restart, `C` demo | Immediate transition from `DEMO` to `PS2`; responsive movement and hotkeys | [ ] |
| `GM-04` | PSX Controller (`J17`) | Connect Sony PS1/PS2 pad; test D-Pad, face buttons, `Start`, `Select` | HUD switches to `PSX`; movement, fire, pause, and mute all respond accurately | [ ] |
| `GM-05` | Chiptune Audio & SFX | Listen on RCA `J7` during combat and power-up pickups | Continuous 3-voice melody + bass + laser/explosion SFX with zero DMA stutter | [ ] |
| `GM-06` | Graphics & Tear-Free Swap | Watch horizontal/vertical scrolling starfield and fast sprite movement | Zero screen tearing, clean transparency on sprites, crisp HUD bar | [ ] |
| `GM-07` | 5-Minute Soak Test | Leave running for 5 minutes (demo or play) while logging serial output | No watchdog reset, no heap leak (`free heap` constant), stable frame rate | [ ] |

</div>

---

## 7. Suite 6 — VT100 TV Terminal & GPIO/I²C Monitor (`tv_terminal`)

Flash: `pio run -e tv_terminal --target upload --upload-port COM7`

<div align="center">

| ID | Test Case | Procedure | Expected Pass Criteria | Status |
| :---: | --- | --- | --- | :---: |
| `TM-01` | Boot & `I2S` Off Verification | Reset board and read `115200` baud boot line | `[TERM] READY baud=115200 pcf8575=OK(0x20) i2c_count>=1 addrs=0x20 ...` | [ ] |
| `TM-02` | ANSI Color & Cursor RX | Send `\x1b[2J\x1b[H\x1b[32mGREEN\x1b[0m \x1b[36mCYAN\x1b[0m\r\n` over `COM7` | TV clears and displays crisp colored text immediately with no garbled bytes | [ ] |
| `TM-03` | VT100 DSR & CPR Replies | Send `\x1b[5n` and `\x1b[6n` over `COM7` | Replies `\x1b[0n` and accurate 1-indexed `\x1b[<row>;<col>R` | [ ] |
| `TM-04` | Scrolling & Burst Flood | Send 50 lines of 42-char text in one burst at `115200` baud | Clean upward scroll without dropped characters or RX buffer overflow | [ ] |
| `TM-05` | Baud Rate Switching | Press `F3` / `Ctrl+B` repeatedly | Status bar cycles `115200 → 57600 → 38400 → 19200 → 9600`; RX works at new baud | [ ] |
| `TM-06` | Local Echo & Hotkeys | Test `F4`/`Ctrl+E` (echo), `Ctrl+L` (clear), arrows (`ESC[A..D`), `Ctrl+C` | Echo toggles cleanly; screen clears; control bytes transmit on TX | [ ] |
| `TM-07` | External Board Console | Wire TX/RX/GND (3.3 V logic!) to Luckfox Pico, ESP32-P4, STM32, or AgonLight2 | Interactive shell/REPL works standalone with PS/2 keyboard + composite TV | [ ] |
| `TM-08` | `PCF8575` 16-Bit Toggle | Press `F2` (Monitor), press `0–9`, `A–F`, `H`, `L` | On-screen `H`/`L` grid and `IN`/`OUT` masks update; verify pins with LED/DMM | [ ] |
| `TM-09` | I²C Bus Scanner (`S`) | Attach a 3.3 V I²C sensor to `J12` (`GPIO2`/`GPIO0`) and press `S` | Both `0x20` (`PCF8575`) and the external device address appear cleanly | [ ] |
| `TM-10` | ADC `A0` Monitor | Apply `0 V` and `0.50 V` (max **`1.0 V`** directly on ESP-12F `ADC`/`TOUT`; no onboard divider!) | Raw count, `0.00–1.00 V` readout, and horizontal bargraph track smoothly | [ ] |

</div>

---

## 8. Test Sign-Off Summary

<div align="center">

| Suite | Environment | Commit / Tag | Tester | Date | Result | Notes |
| --- | :---: | :---: | :---: | :---: | :---: | --- |
| Suite 1 — PC & Build | All 6 envs | | | | Pending | |
| Suite 2 — Bring-Up | `hw_test` | | | | Pending | |
| Suite 3 — Benchmarks | `bench_suite` | | | | Pending | |
| Suite 4 — Wi-Fi TV v1.0 | `wifi_tv` | | | | Pending | |
| Suite 5 — Retro Game | `retro_game` | | | | Pending | |
| Suite 6 — VT100 Terminal | `tv_terminal` | | | | Pending | |
| Suite 7 — OTA & SD Launcher | `ota_launcher` | | | | Pending | |

</div>
