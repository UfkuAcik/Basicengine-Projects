# Unified ESP-12F Benchmark Suite (`projects/bench_suite`)

Automated performance and peripheral stress-test suite for the **BASIC Engine Rev.2** (`ESP-12F` @ `160 MHz` + `VS23S010D-L`), built on the shared [`lib/basicengine_hal/`](../../lib/basicengine_hal/) C++ library. Prints structured `[BENCH]` metrics to serial (`115200` baud) and renders a live scoreboard directly on the composite TV output.

## Benchmarks Included

- **System & Heap:** CPU clock, Flash size, free heap, largest contiguous block, and fragmentation percentage.
- **CPU Compute:** Integer arithmetic throughput (`MOPS`), `64 KB` CRC32 throughput (`KB/s`), and fixed-point `128 × 96` Mandelbrot render time (`ms`).
- **VS23S010 SPI Clock Sweep:** Tests `11.0`, `14.0`, `18.0`, `20.0`, and `26.6 MHz` with `1 KB` VRAM integrity verification (`testVramBlock`) plus full-frame `256 × 192` per-scanline and 16-row burst block timings (`ms`, `FPS`, `KB/s`). Automatically picks the fastest verified clock.
- **Shared HSPI MicroSD (`J1`):** `64 KB` sequential write/read test with CRC32 verification (`MB`, `KB/s`).
- **PCF8575 I²C Expander (`U3` @ `0x20`):** Probes the chip and measures `100 kHz` vs. `400 kHz` 16-bit read throughput (`reads/sec`).
- **PSX Controller (`J17`) & PS/2 Keyboard (`J8`):** Polls `VS23S010` `PIO4–PIO7` for Sony PS1/PS2 controllers and initializes interrupt-driven PS/2 input.
- **5-bit I2S Audio (`GPIO3`):** Plays a brief `880 Hz` completion chime.

## Measured Results (BASIC Engine Rev.2, ESP-12F @ 160 MHz)

Recorded live via `COM7` (`115200` baud) on assembled Rev.2 hardware:

- **System & Heap:** `160 MHz` CPU · `4096 KB` Flash · `39,480 B` free heap (`0%` fragmentation)
- **CPU Compute:** `31.9 MOPS` integer mix · `1,657 KB/s` CRC32 (`64 KB`, `0x3F3FDF5F`) · `66 ms` Mandelbrot (`128 × 96`, 24 iter)
- **MicroSD (`J1`, shared HSPI @ `10 MHz`):** `7,454 MB` card · **`187–424 KB/s` write** · **`473–497 KB/s` read** · `CRC32 0xD632451A` (**PASS**)
- **PCF8575 I²C (`0x20`):** `state = 0xFFFF` · `2,421 reads/s` (`100 kHz`) · `10,302 reads/s` (`400 kHz`)
- **PSX (`J17`) / I2S (`GPIO3`) / PS/2 (`J8`):** `PSX init OK` (`NO_PAD`) · `I2S PASS` · `PS/2 READY`

<div align="center">

| SPI Clock | VRAM Integrity (`1 KB`) | Line Write (`256×192`) | Block Write (`16-row`) |
| :---: | :---: | :---: | :---: |
| `11.0 MHz` | PASS | `43.9 ms` (`22.7 FPS`, `1,091 KB/s`) | `43.2 ms` (`23.0 FPS`, `1,108 KB/s`) |
| **`14.0 MHz` (solid)** | **PASS** | **`33.8 ms` (`29.5 FPS`, `1,417 KB/s`)** | **`32.9 ms` (`30.3 FPS`, `1,456 KB/s`)** |
| `18.0 MHz` (marginal) | PASS / FAIL* | `28.8 ms` (`34.6 FPS`, `1,665 KB/s`) | `27.7 ms` (`36.0 FPS`, `1,728 KB/s`) |
| `20.0 MHz` | FAIL | `23.8 ms` (`41.8 FPS`, `2,008 KB/s`) | `22.7 ms` (`44.0 FPS`, `2,112 KB/s`) |
| `26.6 MHz` | FAIL | `18.8 ms` (`53.0 FPS`, `2,547 KB/s`) | `17.5 ms` (`57.0 FPS`, `2,736 KB/s`) |

</div>

> **Key finding:** On this Rev.2 PCB, **`14.0 MHz`** is consistently rock-solid across runs, whereas **`18.0 MHz`** sits right on the signal-integrity margin (`PASS` on most runs, occasional `FAIL`) and **`20.0 / 26.6 MHz`** always fail `1 KB` VRAM readback verification.
>
> **MicroSD note (shared HSPI & card compatibility):** Because Rev.2 does not populate an external pull-up on `MISO` (`GPIO12`) and ESP8266 `SPI.begin()` clears `GPFPU`, `lib/basicengine_hal` enables `-DSD_CHIP_SELECT_MODE=1` and overrides `sdCsInit()` / `sdCsWrite()` to keep the internal `GPIO12` pull-up active across `SdFs` transactions. `SdBenchHal` / `SpiBus` also wait for internal flash programming (`syncDevice()` / `isBusy()`), clock 64 trailing idle `0xFF` cycles with both chip selects HIGH in `releaseSdBus()`, and run `CMD12` / `0xFD` recovery before `sd.begin()`. Verified live on `COM7` at **`10 MHz`** (`7,454 MB` card, **`187 KB/s` write / `473 KB/s` read**, `CRC32 PASS`).
>
> **Shared-SPI card quirk:** Some MicroSD card controllers fail to ignore `VS23S010` `MOSI`/`SCK` traffic while `SD_CS` (`GPIO16`) is HIGH. In isolation testing, a fast 8 GB card passed two consecutive cold-boot `SdFs` benchmarks (`424 KB/s` write / `497 KB/s` read, `T1:P`, `T2:P(00)`, `P0:FF`) yet immediately latched `DO=0` (`P1:00`, `T3:F(01)`) after a single `4 MHz` `VS23S010` `fillRect()` transfer until a true `0 V` power cycle (unplugging FTDI as well to eliminate ESD-diode back-powering). Shared-SPI-compliant cards survive `VS23S010` traffic and warm resets cleanly.

## Interactive PS/2 Modes

<div align="center">

| Key | View / Action |
| :---: | --- |
| `1` | Summary scoreboard on TV |
| `2` | Re-run & display SPI clock sweep table |
| `3` | Render live `128 × 96` Mandelbrot |
| `4` | Live peripheral monitor (`PCF8575` 16-bit state, `PSX`, `PS/2`, heap) |
| `5` | Composite TV calibration grid & color swatches |
| `R` | Re-run the full benchmark suite |
| `F12` / `O` | Enter Universal OTA & MicroSD `/fw/*.bin` launcher (`Esc` reboots) |

</div>

## Build & Upload

From the **repository root**:

```powershell
pio run -e bench_suite
pio run -e bench_suite --target upload
pio device monitor -e bench_suite
```

*(Or run `pio run` / `pio run -t upload` directly inside `projects/bench_suite/`.)*
