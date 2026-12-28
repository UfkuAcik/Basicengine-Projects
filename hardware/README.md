# BASIC Engine Rev.2 Hardware Package

This directory contains the **unmodified shared hardware files** for the **BASIC Engine Rev.2** board, originally designed by **Ulrich Hecht (`uli`)** in [uli/basicengine-pcb](https://github.com/uli/basicengine-pcb), together with an updated **global-supplier Bill of Materials (BOM)** using currently available drop-in component alternatives.

> [!NOTE]
> The original BASIC interpreter is not included in this repository. The shared Rev.2 KiCad sources and fabrication Gerbers are mirrored unmodified from `uli/basicengine-pcb`, and the low-level `VS23S010D-L` video timing and 5-bit I2S DMA audio drivers in `lib/basicengine_hal/` are adapted from `uli/basicengine-firmware` (MIT).

## Contents

- [`kicad_rev2/`](kicad_rev2/) — Original upstream BASIC Engine Rev.2 KiCad project, schematic, PCB layout, and symbol cache (`basicengine.pro`, `basicengine.sch`, `basicengine.kicad_pcb`, `basicengine-cache.lib`).
- [`gerbers/basicengine-gerber-rev2.zip`](gerbers/basicengine-gerber-rev2.zip) — Ready-to-order PCB Gerber & drill archive from the upstream `rev2` release.
- [`bom/BOM.md`](bom/BOM.md) — Human-readable global BOM with DigiKey, Mouser, and TME sourcing links.
- [`bom/basic_engine_rev2_bom.xlsx`](bom/basic_engine_rev2_bom.xlsx) — Formatted 3-sheet Excel workbook (`BOM`, `Assembly Notes`, `Mechanical Verification`).
- [`bom/basic_engine_rev2_bom.csv`](bom/basic_engine_rev2_bom.csv) — Plain UTF-8 CSV export for distributor BOM upload tools.

## PCB Fabrication Specifications

Upload [`gerbers/basicengine-gerber-rev2.zip`](gerbers/basicengine-gerber-rev2.zip) unmodified to your preferred board house (e.g., JLCPCB or PCBWay):

<div align="center">

| Parameter | Value |
| --- | --- |
| Dimensions | `85 × 56 mm` (Raspberry Pi 3 form factor) |
| Layer count | `2` |
| Material / Thickness | `FR4`, `1.6 mm` |
| Copper weight | `1 oz` |
| Surface finish | HASL (lead or lead-free) |

</div>

## Key Drop-In Substitutions & Global Sourcing

The original Rev.2 PCB is kept completely untouched while the BOM is updated to fixed, globally orderable manufacturer part numbers:

- **`U1` — `VLSI Solution VS23S010D-L`** (video controller + 128 KB SRAM): Sourced via **TME** (backup: VLSI Webstore). Ordering 2 pcs is recommended due to periodic stock constraints.
- **`U2` — `Ai-Thinker ESP-12F`**: Upgraded drop-in for ESP-12E with improved PCB antenna (available via Mouser / Adafruit 2491, LCSC, or AliExpress).
- **`U3` — `PCF8575`** (16-bit I²C GPIO expander, SSOP-24): Built with NXP `PCF8575TS/1,118`; for new orders, use the active pin-compatible **TI `PCF8575DBR`** from DigiKey/Mouser/TME.
- **`U4` — `onsemi NCP1117ST33T3G`**: Fixed-MPN drop-in for generic AMS1117-3.3.
- **`U5` — `Toshiba 74HC04D`**: Drop-in hex inverter (alternatives: Nexperia `74HC04D,653`, TI `SN74HC04DR`).
- **`J1` — `ATTEND 112J-TDAR-R01`**: Mechanically verified push-push MicroSD slot matching the Rev.2 `Conn_uSDcard` footprint.
- **`J9` — `TE Connectivity 2013499-1`**: Mechanically verified Micro-USB-B power receptacle matching `AB2_USB_MICRO_SMD`.

See [`bom/BOM.md`](bom/BOM.md) for the complete component table and mechanical verification notes.

## Critical Rev.2 Assembly Errata

> [!IMPORTANT]
> Check these three items carefully before powering up a freshly assembled board:
> 1. **`R6` (Video Termination):** The Rev.2 PCB silkscreen incorrectly prints **`22R`**. **`75 Ω`** (`CR1206-FX-75R0ELF`, 1206) **must be populated** for proper composite video impedance.
> 2. **`C3` / `C4` (Crystal Load Caps):** Populate **`56 pF`** C0G/NP0 1206 capacitors (`CC1206JKNPOCBN560`).
> 3. **`Y1` (Video Crystal):** Populate a **`3.579545 MHz`** HC49/U crystal (`830003056B`) for the default NTSC video mode.

## Flashing Header (`J3` + `J10`)

The Rev.2 board exposes a contiguous 7-pin 2.54 mm programming row (`J3` 1×6 + `J10` 1×1 `RTS`). Always use **3.3 V UART logic**, leave `J3-4` (`VCC`) and `J3-5` (`CTS`) unconnected, and power the board via **Micro-USB (`J9`)**. See the [FTDI wiring diagram](../docs/images/ftdi_wiring_diagram.png) and the main [README](../README.md#ftdi-programming-wiring) for the complete pin mapping.

## Upstream Credits

- Original PCB & schematics: **Ulrich Hecht (`uli`)** — [github.com/uli/basicengine-pcb](https://github.com/uli/basicengine-pcb)
- Original BASIC Engine site: [basicengine.org](https://basicengine.org)
- Assembling guide video (by Uli): [BASIC Engine Soldering on YouTube](https://www.youtube.com/watch?v=DTTEZJDEUIA)

## License & Copyright Notice

- **Global BOM (`bom/`) and documentation (`README.md`):** Covered by this repository's **MIT License** ([`LICENSE`](../LICENSE), `Copyright (c) 2026 Gökhan Gönen`).
- **KiCad sources (`kicad_rev2/`) and Gerbers (`gerbers/basicengine-gerber-rev2.zip`):** Mirrored unmodified from [`uli/basicengine-pcb`](https://github.com/uli/basicengine-pcb) (`Copyright © Ulrich Hecht`). Upstream does not publish an explicit license file, so these hardware design files remain under the upstream author's copyright and are **not** covered by this repository's MIT license grant.
