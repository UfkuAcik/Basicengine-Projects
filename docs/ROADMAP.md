# BASIC Engine Projects — Phase 2 & Future Roadmap

Planned upgrades and new benchmark/project targets for the **BASIC Engine Rev.2** board.

---

## Phase 2A — Wi-Fi TV & Firmware Upgrades (`projects/wifi_tv/`)

- [x] **Bidirectional ESP → GUI Live Telemetry:** Streams `fps`, `v_kbps`, `t_kbps`, `read_us`, `spi_us`, `swap_us`, `adrop`, `agap`, `rssi`, `phy`, `heap`, and `frag` over UDP `:5002` every `500 ms`.
- [x] **GUI Live Telemetry Graphs & Export:** 4 real-time Canvas sparklines (`FPS`, `KB/s`, `SPI µs`, `Free Heap KB`), ESP telemetry tiles, and CSV/JSON export are integrated into `gui.py`.
- [x] **On-Screen TV HUD Overlay & Test Patterns:** A toggleable RAM-blitted top-row OSD HUD (`FPS / KB/s / RSSI / heap`), runtime PAL/NTSC switching, and `Ready` / `Bars` / `Grid` test patterns are supported.
- [x] **Wi-Fi OTA & MicroSD Firmware Switcher:** Shared `hal/ota_hal.*` (`ArduinoOTA`, HTTP `/` Save-to-SD Web OTA, `/update`, and offline MicroSD `/fw/*.bin` flashing via PS/2 keys `1–9`) is integrated across all 6 projects and accessible via `F12`.
- [x] **mDNS Auto-Discovery (`basicengine.local`):** Advertises `_basicengine._tcp` (`:5000`) & `_http._tcp` (`:80`) via mDNS plus zero-dependency UDP `:5002` `BE_DISCOVER` with one-click **Discover** in `gui.py`.
- [ ] **Adaptive Compression & Dynamic FPS:** Tile / dirty-rect delta encoding and dynamic keyframe/FPS adaptation driven by ESP heap and network pressure are planned.
- [x] **Embedded Web Configuration Portal:** Lightweight dark-themed HTTP `:80` settings page on the ESP-12F with EEPROM persistence and automatic SoftAP fallback (`BasicEngine-TV` @ `192.168.4.1`) for configuring Wi-Fi SSID/password, PAL/NTSC, SPI clock (`11/14/18 MHz`), and boot HUD without recompiling.
- [x] **Bidirectional Input Forwarding:** Forwards PS/2 keyboard and PlayStation (`J17`) controller events from the BASIC Engine back to the host PC over UDP `:5002`.

---

## Phase 2B — Shared HAL Completion (`lib/basicengine_hal/`)

- [x] **PlayStation 1/2 Controller Driver (`hal/psx_hal.*`):** Polling driver for the onboard `J17` PSX controller port.
- [x] **PCF8575 16-bit I²C GPIO Expander Driver (`hal/pcf8575_hal.*`):** Supports `U3` at I²C address `0x20` (`GPIO2` SDA, `GPIO0` SCL).
- [x] **MicroSD Standalone Playback / Streaming Helper (`hal/sd_bench_hal.*`):** Reusable HSPI MicroSD reader/benchmark helper sharing the bus cleanly with `VS23S010` (`-DSD_CHIP_SELECT_MODE=1` `GPIO12` pull-up, `isBusy()` waits, trailing idle clocks, `CMD12`/`0xFD` recovery).
- [x] **Universal OTA & MicroSD Multi-App Launcher (`hal/ota_hal.*`):** Shared EEPROM Wi-Fi reader (`0xBE202602`), SoftAP fallback (`BasicEngine-OTA` @ `192.168.4.1`), `ArduinoOTA`, Save-to-SD HTTP uploader, and offline `/fw/*.bin` flasher.

---

## Phase 2C — New Projects & Benchmarks (`projects/`)

- [x] **Unified ESP-12F Benchmark Suite (`projects/bench_suite/`):** Automated stress tests covering CPU integer/CRC32, SPI VRAM throughput across `11 / 14 / 18 / 20 / 26.6 MHz`, MicroSD sequential read/write (`SdFs` + `CMD0` diagnostics), `PCF8575` I²C (`100/400 kHz`), `PSX` poll, and heap fragmentation — rendered as a live TV scoreboard with serial report output. *(Verified live on Rev.2 hardware: `14.0 MHz` consistently solid, `18.0 MHz` marginal PASS/FAIL, `31.9 MOPS`, `66 ms` Mandelbrot, MicroSD `10 MHz` `187–424 KB/s` write / `473–497 KB/s` read `PASS`, `10,302 reads/s` I²C @ `400 kHz`.)*
- [x] **Retro Game / Demo Engine (`projects/retro_game/`):** Double-buffered tilemap + sprite blitter + 5-bit I2S chiptune wave synthesizer playable with PS/2 keyboard or PSX controller. *(Verified live on Rev.2 hardware: `24 FPS` steady, `0.63–0.79 ms` CPU render, `32.95 ms` SPI @ `14.0 MHz`, `~15,760` audio samples / `2 s`, `43,920 B` free heap, `0%` frag.)*
- [x] **Composite-TV Serial Terminal / GPIO Monitor (`projects/tv_terminal/`):** Standalone VT100-style composite terminal (`GPIO3` RX free, I2S disabled) with PS/2 keyboard and live `PCF8575` / I²C / ADC (`0–1.0 V`) / PSX monitor. *(Verified live on Rev.2 hardware: ANSI color/cursor RX, DSR `ESC[0n` & CPR `ESC[3;1R` replies, `PCF8575` `0x20` found by I²C scan, `44,056 B` free heap.)*
- [x] **Base OTA & MicroSD Launcher (`projects/ota_launcher/`):** Lightweight one-time FTDI base firmware (`RAM 44.5%`, `Flash 36.2%`) for switching all 6 projects wirelessly or offline from MicroSD `/fw/*.bin`. *(Verified live: `ota_launcher → wifi_tv` wireless OTA `100% Result: OK` in `18.9 s`.)*

---

## Phase 2D — Wi-Fi Streamer Engine Optimizations (Python & ESP-12F)

### ESP-12F Receiver Engine (`projects/wifi_tv/src/main_stream.cpp` + `lib/basicengine_hal/`)

- [x] **2× SPI Write Cost Eliminated (`writeScanlineBoth` → single `backBuffer_` write):** Paired with 2-frame double-buffer delta tracking (`flags = 0x03`) so each changed row is written to VRAM once instead of twice (~2× SPI speedup while preserving VBlank double buffering).
- [x] **Batched Consecutive Changed Rows (`writeScanlineBlock`):** Up to 8 adjacent dirty scanlines are combined into a single SPI burst transfer to reduce chip-select and address overhead.
- [x] **Single-Burst TCP Frame Read Buffer:** A `1 KB` `TcpReader` burst buffer in RAM is used before RLE decoding, eliminating per-byte `client.read(&control, 1)` lwIP call overhead.
- [x] **Redundant Identity Palette Loop Skipped:** The `identityPalette_` fast path in `Vs23s010Hal::writeScanlineAt()` writes directly from `pixels` when using the default 1:1 palette.
- [x] **Higher SPI Clocks (`20–26.6 MHz`) & `IRAM_ATTR` Hot Paths Tested:** Benchmarked on live Rev.2 hardware (`14.0 MHz` consistently PASS, `18.0 MHz` marginal, `20.0 / 26.6 MHz` FAIL); `decodeRleRowFromBuf()` is placed in `IRAM_ATTR`.
- [x] **Audio Jitter Concealment:** UDP audio sequence-gap detection with smooth fade-to-silence concealment on 1–3 packet drops. *(Optional raw UDP video transport remains a future experiment.)*

### Python PC Streamer Engine (`projects/wifi_tv/pc_streamer/streamer.py`)

- [x] **NumPy-Vectorized `encode_row_rle()`:** `np.flatnonzero(arr[1:] != arr[:-1])` transition detection is used (`~7.0 ms` per full 192-row keyframe).
- [x] **Unnecessary Forced Periodic Keyframes Removed on TCP:** Defaults to `--keyframe-interval 0` (initial 2-frame sync + changed-rows-only).
- [x] **2-Frame Double-Buffer Delta Tracking:** `prev_buffers[frame_idx & 1]` is tracked so the ESP-12F only updates its active `backBuffer_` once per changed row.
- [x] **Chroma-Weighted CIELAB LUT (`ntsc_lut_lab_v1.npy`) & 12× Optical Bayer Dithering:** Weighted Lab distance (`0.72 * dL² + 1.55 * da² + 1.55 * db²`) plus `48/16` Bayer scaling (`Vivid Cinema` preset) are applied to preserve warm hues and smooth NTSC gradients.
- [x] **Instant Live Tuning & In-Process Seek (`stdin` JSON):** NumPy `_apply_color_eq()`, live `Preset`/`Dither`/`CIELAB`/`Audio` updates on the next frame, and fast in-process FFmpeg `seek` / `restart_media` are handled without tearing down the TCP socket.
- [x] **Decoupled Producer-Consumer Frame Mailbox:** Frames are fed from dedicated capture threads into a 1-slot `FrameMailbox` (dropping stale frames in Live Desktop mode) or bounded queue for video files.
- [x] **Fast `mss` Desktop Capture & Shared A/V Clock:** Desktop capture is handled via `mss` with OpenCV/Pillow letterboxing (FFmpeg `gdigrab` fallback), and video & audio are paced against a shared `stream_epoch` clock.
