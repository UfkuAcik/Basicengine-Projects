# Composite-TV VT100 Terminal & GPIO/I²C Monitor (`tv_terminal`)

Turns the **BASIC Engine Rev.2** into a standalone **`42 × 22` VT100/ANSI composite TV serial terminal** with a **PS/2 keyboard**, plus a live **GPIO / `PCF8575` / I²C / ADC / PSX diagnostic monitor**.

> [!IMPORTANT]
> **`GPIO3` (`U0RXD`) UART RX Free:** Unlike `wifi_tv`, `hw_test`, `bench_suite`, and `retro_game`, this firmware intentionally does **not** initialize `I2sAudioHal`, leaving `GPIO3` completely free as the hardware `Serial` RX pin for connecting external SBCs/MCUs (Luckfox Pico, ESP32-P4, STM32, AgonLight2, or a PC FTDI adapter).

## Supported Modes

### 1. VT100 / ANSI Serial Terminal (`F1`)
- **`42 cols × 22 rows`** text grid with top status bar (baud rate, echo state, RX counter) and bottom hotkey bar.
- **8-Color ANSI SGR Support** mapped directly to vivid `VS23S010` NTSC palette colors.
- **CSI Sequences:** `ESC[2J` (clear), `ESC[H` / `ESC[r;cH` (cursor move), `ESC[K` (erase to EOL), `ESC[A/B/C/D` (arrows), `ESC[m` (colors & inverse), `ESC[5n` (DSR device status reply `ESC[0n`), `ESC[6n` (cursor position report `ESC[row;colR`).
- **Control Characters:** `\r`, `\n`, `\b`, `\t` (4-space stops), `0x0C` (form-feed clear).
- **PS/2 Input:** Sends ASCII, Enter (`\r`), Backspace, Tab, `Esc`, Arrow keys (`ESC[A..D`), and `Ctrl+A..Z` directly over UART TX.
- **Quiet TX Line:** Emits a single `[TERM] READY` summary line on boot, then sends zero unsolicited text so attached UART consoles stay clean.

### 2. Live GPIO / `PCF8575` / I²C Monitor (`F2`)
- **`PCF8575` (`0x20`) 16-Bit Visualizer:** Displays live input state (`H`/`L`) for `P00–P07` and `P10–P17` plus hex `IN` / `OUT` masks.
- **Interactive Pin Toggling:** Keys `0–9` toggle `P00–P09`, `A–F` toggle `P10–P15`, `H` drives all HIGH (`0xFFFF`), `L` drives all LOW (`0x0000`).
- **On-Demand I²C Bus Scanner (`S`):** Scans `0x03–0x77` on `SDA=GPIO2, SCL=GPIO0` and lists all responding devices.
- **Live Analog & Peripheral Telemetry:** `A0` ADC bargraph (`0..1023` + voltage), `PSX J17` status/button bitmask, last PS/2 scancode, baud rate, RX/ANSI counters, free heap, fragmentation, and uptime.

## Hotkeys

<div align="center">

| Key | Action |
| :---: | --- |
| `F1` | Switch to VT100 Terminal view |
| `F2` | Switch to GPIO / `PCF8575` / I²C Monitor view |
| `Ctrl+M` | Toggle Terminal / Monitor view |
| `F3` / `Ctrl+B` | Cycle UART baud rate (`115200 / 57600 / 38400 / 19200 / 9600`) |
| `F4` / `Ctrl+E` | Toggle local echo |
| `Ctrl+L` | Clear terminal screen |
| `0–9`, `A–F` | Toggle `PCF8575` pin (Monitor view) |
| `H` / `L` | Set all `PCF8575` pins HIGH / LOW (Monitor view) |
| `S` | Re-scan I²C bus (Monitor view) |
| `F12` | Enter Universal OTA & MicroSD `/fw/*.bin` launcher (`Esc` cancels) |

</div>

## Build & Flash

From the repository root:

```powershell
pio run -e tv_terminal
pio run -e tv_terminal --target upload --upload-port COM7
pio device monitor -e tv_terminal
```
