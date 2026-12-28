# BASIC Engine Projects

This monorepo was created as a collection of custom **C++ (PlatformIO / Arduino)** firmware projects and hardware benchmarks for the **ESP-12F (ESP8266)** based **BASIC Engine Rev.2**. Rather than running the original BASIC interpreter, these projects are designed to stress-test the ESP-12F's CPU throughput, Wi-Fi bandwidth, high-speed SPI VRAM streaming, DMA audio, and peripheral buses on a **hand-assembled Rev.2 board built with currently available global drop-in parts**. All projects share a custom C++ HAL library whose low-level video and audio drivers are adapted from the original BASIC Engine firmware.

## Credits & Upstream Attribution

The **BASIC Engine** hardware platform and its low-level bare-metal drivers were created by **Ulrich Hecht (`uli`)** and contributors:

- Original hardware & KiCad PCB files: [uli/basicengine-pcb](https://github.com/uli/basicengine-pcb)
- Original BASIC Engine firmware & reference drivers: [uli/basicengine-firmware](https://github.com/uli/basicengine-firmware)
- Official project website: [basicengine.org](https://basicengine.org)

**Upstream Scope & Driver Attribution:**
- **Adapted from [`uli/basicengine-firmware`](https://github.com/uli/basicengine-firmware) (MIT) and VLSI Solution examples:** The `lib/basicengine_hal/` hardware layer uses the upstream project's low-level **`VS23S010D-L` NTSC/PAL video timing** (protoline construction, sync/burst/blanking math, PLL line lengths, line index table format, and native 256-color NTSC palette), **register map & SPI transaction protocol** (including `Marko Lukat`'s ESP8266 fixes), and **ESP8266 5-bit I2S / SLC DMA PWM audio engine** (`GPIO3`).
- **Mirrored unmodified hardware files:** The shared Rev.2 KiCad sources and fabrication Gerbers under [`hardware/`](hardware/) are copied unmodified from [`uli/basicengine-pcb`](https://github.com/uli/basicengine-pcb).
- **Custom code added in this repository:** The BASIC interpreter is not included. All application firmware (`wifi_tv`, `hw_test`, `bench_suite`, `retro_game`, `tv_terminal`, `ota_launcher`), the Python v1.0 Delta+RLE desktop/video streamer and studio-dark GUI, the shared-HSPI MicroSD hardening, the Universal OTA & MicroSD `/fw/*.bin` launcher, the global-supplier BOM, and the diagrams/documentation were developed specifically for this repository on top of that base.

---

## Assembled Rev.2 Hardware & FTDI Setup

Hand-assembled BASIC Engine Rev.2 board populated with modern drop-in parts (`ESP-12F`, `VS23S010D-L`, `NCP1117ST33T3G`, `74HC04D`, `PCF8575`, `ATTEND` MicroSD, `TE` Micro-USB) wired to an FT232RL 3.3 V USB-to-UART adapter alongside composite video (yellow) and mono audio (red) RCA cables:

<p align="center">
  <img src="docs/images/hardware_ftdi_setup.jpg" alt="Assembled BASIC Engine Rev.2 board wired to FT232RL FTDI adapter" width="460" />
</p>

---

## FTDI Programming Wiring

The BASIC Engine Rev.2 exposes a contiguous 7-pin `2.54 mm` programming row made of **`J3` (1×6)** and **`J10` (1×1 `RTS`)**. Use a **3.3 V FT232RL / FTDI** adapter connected to your PC via USB, while powering the BASIC Engine separately through **Micro-USB (`J9`)**:

<p align="center">
  <img src="docs/images/ftdi_wiring_diagram.png" alt="BASIC Engine Rev.2 to FTDI wiring diagram" width="960" />
</p>

<p align="center">
  <em>Vector source: <a href="docs/images/ftdi_wiring_diagram.svg">docs/images/ftdi_wiring_diagram.svg</a></em>
</p>

<div align="center">

| Board Pin | PCB Silkscreen | Net / ESP-12F Signal | FTDI (FT232RL) Pin | Wire Color (Photo) | Purpose |
| --- | :---: | --- | :---: | :---: | --- |
| `J3-1` | `DTR` | `/DBG_DTR` → `GPIO0` (Pin 12, 10k pull-up `R4`) | `DTR` | Purple | Auto-bootloader select |
| `J3-2` | `RX` | `/DBG_RX` → `TXD0` (Pin 16) | `RX` (RXD) | Green | ESP TXD0 → FTDI RX (crossed internally on PCB) |
| `J3-3` | `TX` | `/DBG_TX` → `RXD0` (Pin 15) | `TX` (TXD) | Yellow | FTDI TX → ESP RXD0 (crossed internally on PCB) |
| `J3-4` | *(NC)* | Unconnected (`Net-(J3-Pad4)`) | — | — | Unused |
| `J3-5` | *(NC)* | Unconnected (`Net-(J3-Pad5)`) | — | — | Unused |
| `J3-6` | `GND` | `GND` | `GND` | Black | Common ground reference |
| `J10-1` | `RTS` | `/DBG_CTS` → `RST` (Pin 1, `SW1` Reset) | `RTS` *(side pin)* | Blue | Auto-reset during flashing |

</div>

> [!WARNING]
> - **3.3 V Logic Only:** Verify your FTDI jumper is set to **3.3 V** before connecting. `5 V` TTL levels will damage the ESP-12F.
> - **External Power Required:** Leave FTDI `VCC` and `CTS` unconnected. Power the board through the **Micro-USB port (`J9`)** (or `5 V` on `J4`).
> - **Why `RX ↔ RX` and `TX ↔ TX`?** The Rev.2 PCB **crosses the UART traces internally** so `J3` aligns 1-to-1 with standard FTDI headers: silkscreen **`RX`** routes to ESP-12F **`TXD0`**, and silkscreen **`TX`** routes to ESP-12F **`RXD0`**. Electrically, TX still goes to RX and RX goes to TX.

---

## Projects Catalog

All firmware projects live under [`projects/`](projects/) and share the common C++ hardware abstraction layer in [`lib/basicengine_hal/`](lib/basicengine_hal/):

<div align="center">

| # | Project | PlatformIO Env | Summary | Documentation |
| :---: | --- | :---: | --- | --- |
| 1 | **Wi-Fi TV Streamer** | `wifi_tv` | v1.0 `256 × 192` NTSC/PAL streamer: 2-frame Delta+RLE (TCP `:5000`), `8 kHz` 5-bit I2S audio (UDP `:5001`), telemetry/discovery/input forwarding (UDP `:5002`), live tuning & seek, Web Portal (`:80`) + SoftAP, mDNS, OTA | [`projects/wifi_tv/README.md`](projects/wifi_tv/README.md) |
| 2 | **Hardware Test & Bring-Up** | `hw_test` | Automated boot diagnostics + interactive PS/2 modes for `VS23S010` VRAM/color bars, shared HSPI MicroSD CRC32 throughput, 5-bit I2S audio, and keyboard scancodes | [`projects/hw_test/README.md`](projects/hw_test/README.md) |
| 3 | **Benchmark Suite** | `bench_suite` | Automated ESP-12F CPU (`MOPS`/CRC32/Mandelbrot), `VS23S010` SPI clock sweep (`11–26.6 MHz`), MicroSD, `PCF8575` I²C (`100/400 kHz`), and `PSX` benchmark with live TV scoreboard | [`projects/bench_suite/README.md`](projects/bench_suite/README.md) |
| 4 | **Retro Game Engine (`ASTRO ENGINE`)** | `retro_game` | Double-buffered `256 × 192` strip-rendered space shooter (`24 FPS`, `4 KB` strip RAM), PROGMEM tilemap + 4-bit sprites, 3-voice `8 kHz` I2S chiptune synth, demo AI, PS/2 & `PSX` input | [`projects/retro_game/README.md`](projects/retro_game/README.md) |
| 5 | **VT100 TV Terminal & GPIO Monitor** | `tv_terminal` | Standalone `42 × 22` ANSI/VT100 composite TV serial terminal (`GPIO3` RX free, I2S off) + live `PCF8575` 16-bit pin toggler, I²C bus scanner, `A0` ADC (`0–1.0 V`), and `PSX` monitor | [`projects/tv_terminal/README.md`](projects/tv_terminal/README.md) |
| 6 | **Base OTA & MicroSD Launcher** | `ota_launcher` | Flash **once via FTDI**, then install & switch any project wirelessly (`ArduinoOTA` / HTTP `/update`) or **offline from MicroSD `/fw/*.bin`** (`1–9` keys) with Save-to-SD Web upload | [`projects/ota_launcher/README.md`](projects/ota_launcher/README.md) |

</div>

> **Testing & Roadmap:** Follow the full end-to-end verification checklist in [`docs/TEST_PLAN.md`](docs/TEST_PLAN.md) covering all six firmware environments. Planned future upgrades are tracked in [`docs/ROADMAP.md`](docs/ROADMAP.md).

---

## Showcase

Presented in the same order as the **Projects Catalog** above:

### 1. Wi-Fi TV Streamer (`wifi_tv`)

#### Real TV Output Captures

Frames streamed live over Wi-Fi to the assembled BASIC Engine Rev.2 board and displayed via NTSC composite video (`256 × 192`, 256-color native palette, 4×4 Bayer dithering):

<div align="center">

| Bosphorus Bridge (Perspective-Corrected TV Photo) | Savanna Giraffes (Perspective-Corrected TV Photo) |
| :---: | :---: |
| ![Bosphorus Bridge on composite TV](docs/images/tv_capture_bosphorus.png) | ![Savanna giraffes on composite TV](docs/images/tv_capture_giraffes.png) |

</div>

<p align="center"><strong>Close-Up Wildlife Capture</strong></p>
<p align="center">
  <img src="docs/images/tv_capture_lynx.png" alt="Lynx TV capture" width="520" />
</p>

*Media source credits:*
- *Bosphorus Bridge capture: "[Golden sunset over Istanbul's Bosphorus Bridge with boats and seagull.](https://www.pexels.com/video/sunset-over-istanbul-s-bright-bosphorus-bridge-33679193/)" by **Rahime Gül** on Pexels (used under the free Pexels license).*
- *Wildlife captures (giraffes & lynx): "4K HDR 60FPS Dolby Vision - The Most Advanced Animals Watching Experience Yet! (2160p_60fps_AV1-128kbit_AAC)".*

#### Desktop Streamer Interface (`wifi_tv` v1.0)

Modern studio-dark `customtkinter` control app with one-click UDP **Discover** (`BE_DISCOVER`), **Web UI** portal launch, `Video File` / `Live Desktop` (`mss`) switching, instant live **Video & Audio Tuning** (`Vivid Cinema`, chroma-weighted CIELAB LUT, `8–30 FPS`), responsive in-process **Seek** timeline, live `TV HUD` / `SPI MHz` / `Ready|Bars|Grid` controls, 4 real-time `tk.Canvas` sparklines (`ESP FPS`, `Bandwidth KB/s`, `ESP SPI µs`, `ESP Free Heap KB`), 8 KPI tiles, bidirectional PS/2 & PSX input logging, and CSV/JSON export:

<p align="center">
  <img src="docs/images/gui_preview.png" alt="BASIC Engine Wi-Fi TV Streamer GUI" width="900" />
</p>

### 4. Retro Game Engine (`retro_game`)

Direct `256 × 192` hardware framebuffer capture (`4×` nearest-neighbor upscale) from the live `ASTRO ENGINE` arcade shooter running at `24 FPS` with 3-voice `8 kHz` I2S chiptune audio:

<p align="center">
  <img src="docs/images/retro_game_screenshot.png" alt="ASTRO ENGINE live framebuffer screenshot" width="520" />
</p>

---

### Shared C++ HAL Library (`lib/basicengine_hal/`)

<div align="center">

| Module | Purpose |
| --- | --- |
| `hal/board_pins.h` | Verified ESP-12F & `VS23S010` PIO pin definitions for BASIC Engine Rev.2 |
| `hal/spi_bus.h / .cpp` | Mutual-exclusion HSPI arbitration between `VS23S010` (configurable up to `26.6 MHz`) and MicroSD (`10 MHz`) with `GPIO12` pull-up & trailing idle clocks |
| `hal/vs23s010_hal.h / .cpp` | `VS23S010D-L` NTSC/PAL init (adapted from `uli/basicengine-firmware`), strict `DEVID` guard, identity-palette fast path, scanline/block writes, VBlank page flipping, GPIO (`PIO4–PIO7`), calibration grid |
| `hal/i2s_audio_hal.h / .cpp` | ESP8266 I2S + SLC DMA ping-pong 5-bit PWM audio driver on `GPIO3` (adapted from `uli/basicengine-firmware`) |
| `hal/ps2_hal.h / .cpp` | Interrupt-driven PS/2 keyboard driver (`GPIO4` CLK, `GPIO5` DATA) with scancode & ASCII decoding |
| `hal/pcf8575_hal.h / .cpp` | 16-bit I²C GPIO expander driver for `U3` (`0x20`, `GPIO2` SDA, `GPIO0` SCL, `100/400 kHz`) |
| `hal/psx_hal.h / .cpp` | Sony PS1/PS2 controller polling driver (`J17`) via `VS23S010` `PIO4–PIO7` |
| `hal/sd_bench_hal.h / .cpp` | Reusable shared-HSPI MicroSD mount + `64 KB` CRC32 throughput benchmark helper |
| `hal/ota_hal.h / .cpp` | Universal FTDI-free OTA & MicroSD `/fw/*.bin` offline multi-app launcher (`ArduinoOTA`, HTTP `/` with Save-to-SD, `/update`) |
| `hal/tiny_font.h` | Minimal `5×7` PROGMEM bitmap font for on-screen TV overlays (`drawText` + RAM `drawTextToBuffer`) |

</div>

---

## Hardware & Global Bill of Materials (BOM)

All shared Rev.2 fabrication files and an updated **English, global-supplier BOM** (DigiKey, Mouser, TME, plus VLSI Webstore, Cytron, and JLCPCB/PCBWay for specialty items) are organized under [`hardware/`](hardware/):

- **Hardware Overview & Errata:** [`hardware/README.md`](hardware/README.md)
- **Global BOM (Markdown):** [`hardware/bom/BOM.md`](hardware/bom/BOM.md)
- **Global BOM (Excel, 3 sheets):** [`hardware/bom/basic_engine_rev2_bom.xlsx`](hardware/bom/basic_engine_rev2_bom.xlsx)
- **Global BOM (CSV):** [`hardware/bom/basic_engine_rev2_bom.csv`](hardware/bom/basic_engine_rev2_bom.csv)
- **KiCad Rev.2 Source Files:** [`hardware/kicad_rev2/`](hardware/kicad_rev2/)
- **Fabrication Gerbers:** [`hardware/gerbers/basicengine-gerber-rev2.zip`](hardware/gerbers/basicengine-gerber-rev2.zip)

> [!IMPORTANT]
> **Critical Rev.2 Assembly Errata:**
> - **`R6` (Video Termination):** The Rev.2 PCB silkscreen mistakenly says `22R`. Populate a **`75 Ω`** 1206 resistor (`CR1206-FX-75R0ELF`).
> - **`C3` / `C4` (Crystal Load Caps):** Use **`56 pF`** C0G/NP0 1206 capacitors (`CC1206JKNPOCBN560`).
> - **`Y1` (Video Crystal):** Use a **`3.579545 MHz`** HC49/U crystal (`830003056B`) for the default NTSC video mode.

---

## Quick Start

### Option A — Prebuilt Binaries (Recommended: Flash `ota_launcher` Once via FTDI)

Download prebuilt `.bin` images and `basicengine_sd_fw_pack_v1.0.zip` from **[GitHub Releases](https://github.com/UfkuAcik/Basicengine-Projects/releases)**:

1. Flash **`basicengine_ota_launcher_v1.0.bin`** once over FTDI (`COMx`, `115200` baud).
2. Extract **`basicengine_sd_fw_pack_v1.0.zip`** to the root of a FAT32 MicroSD card so all `.bin` files sit inside **`/fw/`**.
3. Switch between **any** project anytime without FTDI:
   - **Offline via MicroSD:** Press **`1–9`** on the PS/2 keyboard in the launcher (or press **`F12`** in any running project to return to the launcher).
   - **Via Web Browser:** Open `http://<IP>/` to flash from MicroSD or upload a new `.bin` (check **Save copy to MicroSD `/fw/`** so it stays cached for offline switching!).
   - **Via `ArduinoOTA` / PlatformIO:**

     ```powershell
     pio run -e retro_game --target upload --upload-port basicengine.local
     pio run -e tv_terminal --target upload --upload-port 192.168.1.4
     ```

### Option B — Build from Source with PlatformIO

Install [PlatformIO Core](https://platformio.org/install/cli) (or PlatformIO IDE for VS Code) and build any project directly from the **repository root**:

```powershell
pio run -e ota_launcher --target upload
pio run -e wifi_tv
pio run -e hw_test
pio run -e bench_suite
pio run -e retro_game
pio run -e tv_terminal
```

For `wifi_tv`:
1. Copy [`projects/wifi_tv/src/wifi_config.example.h`](projects/wifi_tv/src/wifi_config.example.h) to `projects/wifi_tv/src/wifi_config.h` (ignored by Git) and set your Wi-Fi credentials (or configure them later via the `BasicEngine-TV` SoftAP Web Portal at `192.168.4.1`).
2. On Windows, ensure **Python 3** and **FFmpeg** are on `PATH`, then double-click [`projects/wifi_tv/pc_streamer/starter.bat`](projects/wifi_tv/pc_streamer/starter.bat).

---

## Repository Structure

```text
basicengine-projects/
├── docs/
│   ├── images/
│   │   ├── ftdi_wiring_diagram.png     # 2x rendered FTDI + external USB wiring diagram
│   │   ├── ftdi_wiring_diagram.svg     # Vector source for the wiring diagram
│   │   ├── gui_preview.png             # Modernized Wi-Fi TV v1.0 desktop streamer UI preview
│   │   ├── hardware_ftdi_setup.jpg     # Assembled Rev.2 board + FT232RL setup photo
│   │   ├── retro_game_screenshot.png   # Live 256x192 ASTRO ENGINE framebuffer capture (4x)
│   │   ├── tv_capture_bosphorus.png    # Perspective-corrected TV output photo
│   │   ├── tv_capture_giraffes.png     # Perspective-corrected TV output photo
│   │   └── tv_capture_lynx.png         # Close-up wildlife TV output capture
│   ├── ROADMAP.md                      # Phase 2 & future projects checklist
│   └── TEST_PLAN.md                    # End-to-end test plan across all projects
├── hardware/
│   ├── bom/
│   │   ├── BOM.md                      # Global-supplier BOM (Markdown)
│   │   ├── basic_engine_rev2_bom.csv   # Global-supplier BOM (CSV)
│   │   └── basic_engine_rev2_bom.xlsx  # Global-supplier BOM (3-sheet Excel workbook)
│   ├── gerbers/
│   │   └── basicengine-gerber-rev2.zip # Upstream Rev.2 fabrication Gerbers
│   ├── kicad_rev2/                     # Upstream Rev.2 KiCad schematic & PCB files
│   └── README.md                       # Hardware notes, errata, and fabrication specs
├── lib/
│   └── basicengine_hal/                # Shared C++ HAL library across all projects
│       ├── library.json
│       └── src/hal/
│           ├── board_pins.h
│           ├── i2s_audio_hal.cpp / .h
│           ├── ota_hal.cpp / .h
│           ├── pcf8575_hal.cpp / .h
│           ├── ps2_hal.cpp / .h
│           ├── psx_hal.cpp / .h
│           ├── sd_bench_hal.cpp / .h
│           ├── spi_bus.cpp / .h
│           ├── tiny_font.h
│           └── vs23s010_hal.cpp / .h
├── projects/
│   ├── bench_suite/                    # Unified ESP-12F benchmark suite & TV scoreboard
│   ├── hw_test/                        # Hardware bring-up & diagnostic firmware
│   ├── ota_launcher/                   # Base FTDI-once OTA & MicroSD /fw/*.bin launcher
│   ├── retro_game/                     # Double-buffered arcade shooter + chiptune synth
│   ├── tv_terminal/                    # VT100/ANSI TV terminal + GPIO/I2C monitor
│   └── wifi_tv/                        # Wi-Fi TV receiver firmware + Windows streamer
├── LICENSE                             # MIT License (with upstream scope notes below)
├── platformio.ini                      # Multi-environment root PlatformIO configuration
└── README.md
```

---

## License

- **Original code, HAL additions, streamer, BOM, diagrams, and documentation:** Licensed under the **MIT License** — see [`LICENSE`](LICENSE) (`Copyright (c) 2026 Gökhan Gönen`).
- **Adapted upstream firmware drivers (MIT):** Low-level `VS23S010` video timing, register initialization, NTSC palette, and ESP8266 I2S/SLC DMA PWM audio drivers in `lib/basicengine_hal/` are adapted from [`uli/basicengine-firmware`](https://github.com/uli/basicengine-firmware) (`Copyright (c) 2017-2019 Ulrich Hecht`, `Copyright (c) 2019 Marko Lukat`, based in part on example code by VLSI Solution).
- **Mirrored Rev.2 hardware files (excluded from MIT grant):** Files under [`hardware/kicad_rev2/`](hardware/kicad_rev2/) and [`hardware/gerbers/`](hardware/gerbers/) are mirrored unmodified from [`uli/basicengine-pcb`](https://github.com/uli/basicengine-pcb) (`Copyright © Ulrich Hecht`). Because that upstream repository does not include a separate license file, those KiCad and Gerber files remain under the upstream author's copyright rather than this repository's MIT License.

---

## Support / Donate

Enjoying this project? Instead of buying me a coffee, please consider supporting LÖSEV (Foundation for Children with Leukemia) with a donation.

- [Donate to LÖSEV (English)](https://www.losev.org.tr/en)
- [Donate to LÖSEV (Direct Page — TR)](https://www.losev.org.tr/bagis)
