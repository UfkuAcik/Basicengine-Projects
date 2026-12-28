# Hardware Bring-Up & Diagnostic Suite (`projects/hw_test`)

Standalone hardware verification firmware for the **ESP-12F BASIC Engine Rev.2** PCB, built on top of the shared [`lib/basicengine_hal/`](../../lib/basicengine_hal/) C++ library. Runs automated bring-up checks at boot and provides interactive test modes for validating every core peripheral.

## Hardware Tests

- **VS23S010 composite video:** Strict device ID check (`DEVID == 0x2B00`, enabled via `-DVS23_STRICT_DEVID=1`), single-byte and burst VRAM read/write tests using `0xAA` and `0x55`, NTSC SMPTE color bars (`3.579545 MHz` crystal), grayscale levels, and overscan patterns.
- **MicroSD on shared HSPI:** `64 KB` write/read test with CRC32 verification and throughput reporting in `KB/s`.
- **5-bit I2S PDM/PWM audio:** Output on `GPIO3 / U0RXD`, with a `1 kHz` tone, frequency sweep, and silence output.
- **PS/2 keyboard:** Clock on `GPIO4`, data on `GPIO5`; displays live scancodes and ASCII characters on the TV output.

## Interactive Test Modes

After startup checks finish, use the connected PS/2 keyboard to switch modes:

<div align="center">

| Key | Mode | Sub-actions |
| :---: | --- | --- |
| `1` | **Video patterns** | Press `Space` to cycle test patterns |
| `2` | **Audio output** | `A`: 1 kHz tone · `B`: frequency sweep · `C`: silence |
| `3` | **MicroSD storage** | Press `R` to re-run the `64 KB` CRC32 throughput test |
| `4` | **PS/2 keyboard** | Live scancode & ASCII character display |
| `F12` / `O` | **OTA & SD Launcher** | Enter Universal OTA & MicroSD `/fw/*.bin` switcher (`Esc` reboots) |

</div>

## Verified ESP-12F Pinout

<div align="center">

| Interface | ESP-12F Pins |
| --- | --- |
| VS23S010 HSPI | `GPIO12` MISO, `GPIO13` MOSI, `GPIO14` SCK, `GPIO15` CS |
| MicroSD HSPI | `GPIO16` CS (shares the HSPI signals above) |
| I2S audio data | `GPIO3 / U0RXD` |
| PS/2 keyboard | `GPIO4` CLK, `GPIO5` DATA |
| PCF8575 I²C | `GPIO2` SDA, `GPIO0` SCL, address `0x20` |

</div>

## Hardware & Errata Notes

- 4 MB Flash using `DOUT` mode (`board_build.flash_mode = dout`).
- Use a `3.579545 MHz` HC49/U crystal (`Y1`) for NTSC video (`-DVIDEO_STD_PAL=0`).
- Rev.2 PCB errata: `R6 = 75 Ω` (silkscreen incorrectly prints `22R`); `C3/C4 = 56 pF`. See [`hardware/README.md`](../../hardware/README.md) and the [global BOM](../../hardware/bom/BOM.md).

## Build & Upload

Wire a 3.3 V FTDI adapter following the [FTDI wiring diagram](../../docs/images/ftdi_wiring_diagram.png) and power the board via Micro-USB (`J9`).

From the **repository root**:

```powershell
pio run -e hw_test
pio run -e hw_test --target upload
pio device monitor -e hw_test
```

*(Or run `pio run`, `pio run -t upload`, and `pio device monitor --dtr 0 --rts 0` directly inside `projects/hw_test/`.)*

Serial monitor runs at `115200` baud with `DTR=0` and `RTS=0` so opening the monitor does not reset the ESP-12F into bootloader mode.
