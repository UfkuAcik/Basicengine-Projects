# Wi-Fi TV Streamer (`projects/wifi_tv`)

Streams desktop or video-file content from a Windows PC over Wi-Fi to a **BASIC Engine Rev.2** receiver (`ESP-12F` + `VS23S010D-L`) with optional low-bandwidth 5-bit I2S audio. Built on top of the shared [`lib/basicengine_hal/`](../../lib/basicengine_hal/) C++ library.

## Showcase

### Real TV Output Captures

<div align="center">

| Bosphorus Bridge | Savanna Giraffes |
| :---: | :---: |
| ![Bosphorus Bridge on composite TV](../../docs/images/tv_capture_bosphorus.png) | ![Savanna giraffes on composite TV](../../docs/images/tv_capture_giraffes.png) |

</div>

<p align="center"><strong>Close-Up Wildlife Capture</strong></p>
<p align="center">
  <img src="../../docs/images/tv_capture_lynx.png" alt="Lynx TV capture" width="520" />
</p>

*Media source credits:*
- *Bosphorus Bridge capture: "[Golden sunset over Istanbul's Bosphorus Bridge with boats and seagull.](https://www.pexels.com/video/sunset-over-istanbul-s-bright-bosphorus-bridge-33679193/)" by **Rahime Gül** on Pexels (used under the free Pexels license).*
- *Wildlife captures (giraffes & lynx): "4K HDR 60FPS Dolby Vision - The Most Advanced Animals Watching Experience Yet! (2160p_60fps_AV1-128kbit_AAC)".*

### Desktop Streamer Interface

<p align="center">
  <img src="../../docs/images/gui_preview.png" alt="BASIC Engine Wi-Fi TV Streamer GUI" width="900" />
</p>

## Architecture

### Firmware (`src/main_stream.cpp` — v1.0 Receiver)

- Runs the `ESP-12F` at **`160 MHz`** with `-DPIO_FRAMEWORK_ARDUINO_LWIP2_HIGHER_BANDWIDTH` and Wi-Fi sleep disabled (`NONE_SLEEP_T`).
- **TCP port `5000` (Video + Control):** Receives 2-frame **Delta+RLE** changed-row packets (`0x04`, `flags = 0x03`) using a **1 KB burst TCP reader**, **`IRAM_ATTR` RLE decoder**, **batched `writeScanlineBlock()`** single-buffer VRAM writes (default **`14 MHz` SPI**, runtime-selectable `11 / 14 / 18 MHz`), synchronous per-frame VBlank swaps (`waitVBlankAndSwap()`), and `4 s` read / `8 s` idle timeouts. Control packet `0x05` toggles TV HUD, test patterns (`Ready` / `Bars` / `Grid`), SPI clock, PAL/NTSC mode, and telemetry peer registration.
- **UDP port `5001` (Audio):** Receives `256`-sample `8 kHz` unsigned 8-bit PCM packets (`0x02` header) into a `4 KB` ring buffer (`1 KB` prebuffer) with sequence-gap fade concealment and `< 9 KB` low-heap drop protection, driving 5-bit PWM I2S SLC DMA output on `GPIO3`.
- **UDP port `5002` (Telemetry, Discovery & Input):** Replies to `BE_DISCOVER` broadcasts, streams JSON telemetry every `500 ms` (`fps`, `v_kbps`, `t_kbps`, `read_us`, `spi_us`, `swap_us`, `adrop`, `agap`, `rssi`, `phy`, `heap`, `frag`), and forwards **PS/2** keyboard and **PSX** controller events back to the host PC.
- **Web Config Portal (`:80`), AP Fallback, mDNS & Universal OTA:** Persists Wi-Fi credentials, PAL/NTSC standard, SPI clock, and HUD setting in EEPROM. Automatically falls back to SoftAP **`BasicEngine-TV`** (`192.168.4.1`, password `basicengine` unless customized) if STA connection fails or credentials are unset. Advertises **`basicengine.local`** via mDNS and supports always-on wireless **`ArduinoOTA`** plus browser-based **`/update`** firmware uploads (any project `.bin`).
- **TV HUD & Local Hotkeys:** Toggleable RAM-blitted top-row HUD overlay (`FPS / KB/s / RSSI / heap`), plus local PS/2 hotkeys (`H` = HUD toggle, `G` = cycle pattern when idle, `F12` = Universal OTA & MicroSD `/fw/*.bin` launcher).

### PC Streamer (`pc_streamer/` — v1.0 Engine & Studio GUI)

- **Vectorized NumPy Delta+RLE & 2-Frame Tracking:** Uses `np.flatnonzero` transition detection (`~7 ms` per full 192-row keyframe), 2-frame double-buffer delta tracking (`prev_buffers[frame_idx & 1]`), and initial-sync-only TCP keyframes by default (`--keyframe-interval 0`).
- **Chroma-Weighted CIELAB Palette LUT:** Builds a cached `32×32×32` chroma-weighted **CIELAB** RGB555 → NTSC LUT (`ntsc_lut_lab_v1.npy`) in pure NumPy to keep warm browns, greens, and skin tones vivid without pastel washout (legacy Euclidean RGB available via `--rgb-lut`).
- **Fast `mss` Capture, Live Tuning & In-Process Seek:** Live Desktop mode uses a dedicated **`mss`** capture thread feeding a **1-slot latest-frame mailbox** with `1 s` static-screen keepalive throttling and `SO_SNDBUF = 24 KB` anti-bufferbloat protection (FFmpeg `gdigrab` fallback). Color EQ (`_apply_color_eq`) runs in NumPy, and `gui.py` sends newline-delimited JSON commands over `stdin` for instant live **Preset / Dither / CIELAB / Audio / FPS** tuning and fast in-process **Seek** without closing the TCP socket.
- **Studio-Dark GUI (`gui.py`):** Includes **Discover** (UDP `:5002` + `basicengine.local`), **Web UI** shortcut, live **TV HUD / SPI MHz / Pattern** controls, **`8–30 FPS`** slider, **CIELAB LUT** toggle, 4 live **Canvas sparklines** (`FPS`, `KB/s`, `SPI µs`, `Free Heap KB`), ESP telemetry tiles (`RSSI`, `Heap`, `SPI µs`, `Audio Drop/Gap`), forwarded input event logging, and **CSV / JSON telemetry export**.

### Image Presets

<div align="center">

| Preset | Dithering | Contrast / Saturation Boost | Best For |
| --- | :---: | :---: | --- |
| **Text & UI** | `0%` | Disabled | Crisp desktop interfaces, code, and text |
| **Balanced** | `45%` | Enabled | Palette-matched optical mixing for general video |
| **Vivid Cinema** | `65%` | Enabled | Movies, wildlife, and vibrant NTSC color balance |
| **Color Gradients** | `85%` | Enabled | Maximum Bayer mixing for skies and smooth transitions |

</div>

*(Mild `unsharp` sharpening remains active across all presets.)*

## Quick Start

### 1. Configure & Flash Firmware

1. Copy `src/wifi_config.example.h` to `src/wifi_config.h` (ignored by Git) and set your Wi-Fi credentials.
   - Station mode is enabled by default (`WIFI_USE_AP 0`).
   - Set `WIFI_USE_AP 1` to create a standalone AP at `192.168.4.1`.
2. Wire a 3.3 V FTDI adapter following the [FTDI wiring diagram](../../docs/images/ftdi_wiring_diagram.png) and power the board via Micro-USB (`J9`).
3. Build and upload from the **repository root**:

   ```powershell
   pio run -e wifi_tv
   pio run -e wifi_tv --target upload
   ```

   *(Or run `pio run` / `pio run -t upload` directly inside `projects/wifi_tv/`.)*

4. Connect `J5` (yellow RCA) to an NTSC composite display and `J7` (red RCA) to an audio amplifier/speaker. On boot, the receiver displays `READY <IP>:5000` on screen.

### 2. Launch the Windows Streamer

1. Ensure **Python 3** and **FFmpeg** (`ffmpeg` and `ffprobe` on `PATH`) are installed.
2. Double-click [`pc_streamer/starter.bat`](pc_streamer/starter.bat). It bootstraps `.venv`, installs dependencies from `pc_streamer/requirements.txt`, and opens the GUI.
3. Enter the IP shown on the TV, click **Connect** (or press `Enter`), select **Video File** or **Live Desktop**, tune FPS/dithering, and click **Start Stream**.

For command-line use:

```powershell
pip install -r pc_streamer/requirements.txt
python pc_streamer/streamer.py --help
```
