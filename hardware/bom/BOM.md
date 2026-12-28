# BASIC Engine Rev.2 — Global Bill of Materials (BOM)

This BOM lists **currently available, drop-in compatible parts** from **global distributors** (`DigiKey`, `Mouser`, `TME`, plus `VLSI Webstore`, `Cytron`, and `JLCPCB`/`PCBWay` for specialty items) to build an unmodified **BASIC Engine Rev.2** board.

Spreadsheet & CSV downloads: [basic_engine_rev2_bom.xlsx](basic_engine_rev2_bom.xlsx) · [basic_engine_rev2_bom.csv](basic_engine_rev2_bom.csv)

> [!IMPORTANT]
> **Critical Rev.2 Errata:** `R6` is mistakenly marked `22R` on the Rev.2 PCB silkscreen. Populate a **75 Ω** resistor (`CR1206-FX-75R0ELF`). Use **56 pF** C0G/NP0 capacitors for `C3`/`C4` and a **3.579545 MHz** HC49/U crystal (`830003056B`) for NTSC video output.

## Main Components

| RefDes | Category | Function | Qty (Rec.) | Manufacturer | MPN | Package / Spec | Primary (Backup) | Opt. | Notes |
| --- | --- | --- | :---: | --- | --- | --- | --- | :---: | --- |
| `U1` | IC | Video controller + 128 KB SRAM | 1 (2) | VLSI Solution | `VS23S010D-L` | LQFP-48, 7x7 mm, 0.5 mm pitch | [TME](https://www.tme.eu/en/details/vs23s010d-l/parallel-sram-memories-integ-circ/vlsi/) (VLSI Webstore) | No | Critical, limited-supply IC; ordering 2 pcs as a spare is strongly recommended. Backup: https://webstore.vlsi.fi/ |
| `U2` | Module | ESP8266 Wi-Fi MCU module (4 MB Flash) | 1 | Ai-Thinker | `ESP-12F` | ESP-12 SMD module, 4 MB Flash | [Mouser](https://www.mouser.com/c/?q=ESP-12F) (LCSC / Adafruit / AliExpress) | No | Preferred over ESP-12E for improved PCB antenna. Mouser carries it via Adafruit 2491 (485-2491). |
| `U3` | IC | 16-bit I2C GPIO expander | 1 | NXP / TI | `PCF8575TS/1,118 (Alt: PCF8575DBR)` | SSOP-24, 0.65 mm pitch | [DigiKey](https://www.digikey.com/en/products/result?keywords=PCF8575DBR) (Mouser / TME) | No | Assembled unit uses NXP PCF8575TS/1,118 (now NRND/obsolete at some distributors). Use active TI PCF8575DBR for new builds. |
| `U4` | IC | 3.3 V, 1 A LDO linear regulator | 1 | onsemi | `NCP1117ST33T3G` | SOT-223, 3.3 V fixed, 1 A | [DigiKey](https://www.digikey.com/en/products/result?keywords=NCP1117ST33T3G) (Mouser / TME) | No | Fixed-MPN, readily available replacement for generic AMS1117-3.3. |
| `U5` | IC | Hex inverter logic IC | 1 | Toshiba | `74HC04D` | SOIC-14, CMOS hex inverter | [DigiKey](https://www.digikey.com/en/products/result?keywords=74HC04D) (Mouser / TME) | No | Active drop-in alternatives: Nexperia 74HC04D,653 or TI SN74HC04DR. |
| `R1, R2, R4, R5, R7, R9, R10, R12` | Resistor | 10 kOhm thick-film resistor | 8 (10) | Yageo | `RC1206FR-0710KL` | 1206, 10 kOhm, 1%, 0.25 W | [DigiKey](https://www.digikey.com/en/products/result?keywords=RC1206FR-0710KL) (Mouser / TME) | No | Order 10 pcs for hand-soldering spares. |
| `R3` | Resistor | 1 MOhm thick-film resistor | 1 (2) | Yageo | `RC1206FR-071ML` | 1206, 1 MOhm, 1%, 0.25 W | [DigiKey](https://www.digikey.com/en/products/result?keywords=RC1206FR-071ML) (Mouser / TME) | No | Oscillator feedback resistor for VS23S010 crystal. |
| `R6` | Resistor | 75 Ohm composite video termination resistor | 1 (2) | Bourns Inc. | `CR1206-FX-75R0ELF` | 1206, 75 Ohm, 1%, 0.25 W | [DigiKey](https://www.digikey.com/en/products/result?keywords=CR1206-FX-75R0ELF) (Mouser / TME) | No | CRITICAL ERRATA: Rev.2 PCB silkscreen incorrectly prints '22R'. Must populate 75 Ohm for proper composite video impedance. |
| `R8, R11` | Resistor | 1 kOhm thick-film resistor | 2 (4) | Yageo | `RC1206FR-071KL` | 1206, 1 kOhm, 1%, 0.25 W | [DigiKey](https://www.digikey.com/en/products/result?keywords=RC1206FR-071KL) (Mouser / TME) | No | Order 4 pcs for spares. |
| `C1, C2, C5, C6, C7, C8, C10, C13` | Capacitor | 100 nF ceramic decoupling capacitor | 8 (10) | KEMET | `C1206C104K5RACTU` | 1206, 100 nF, X7R, 50 V | [DigiKey](https://www.digikey.com/en/products/result?keywords=C1206C104K5RACTU) (Mouser / TME) | No | Order 10 pcs for spares. |
| `C3, C4` | Capacitor | 56 pF crystal load capacitor | 2 (4) | Yageo | `CC1206JKNPOCBN560` | 1206, 56 pF, C0G/NP0, +/-5% | [DigiKey](https://www.digikey.com/en/products/result?keywords=CC1206JKNPOCBN560) (Mouser / TME) | No | Use 56 pF C0G/NP0 caps (Rev.1 silkscreen errata listed 10 pF; Rev.2 uses 56 pF). |
| `C9` | Capacitor | 10 uF ceramic capacitor (audio coupling) | 1 (2) | KEMET | `C1206C106J3RACAUTO` | 1206, 10 uF, X7R, 25 V, +/-5% | [DigiKey](https://www.digikey.com/en/products/result?keywords=C1206C106J3RACAUTO) (Mouser / TME) | No | Standard alternative: KEMET C1206C106K3PACTU (10 uF, 25 V, 1206). |
| `C11, C12` | Capacitor | 22 uF ceramic capacitor (LDO bulk) | 2 (4) | KYOCERA AVX | `12063D226KAT2A` | 1206, 22 uF, X5R, 25 V | [DigiKey](https://www.digikey.com/en/products/result?keywords=12063D226KAT2A) (Mouser / TME) | No | Input/output bulk decoupling for U4 (3.3 V LDO). |
| `Y1` | Crystal | NTSC colorburst crystal (3.579545 MHz) | 1 (2) | Wurth Elektronik | `830003056B` | HC49/U, THT, 3.579545 MHz, 20 pF | [DigiKey](https://www.digikey.com/en/products/detail/w%C3%BCrth-elektronik/830003056B/13900127) (Mouser / TME) | No | Matches original Rev.2 NTSC crystal frequency and HC49/U 4.88 mm lead spacing. Backup: https://www.mouser.com/c/?q=830003056B |
| `SW1` | Switch | Tactile reset push-button switch | 1 (2) | Omron | `B3F-1000` | 6x6x4.3 mm, THT momentary | [DigiKey](https://www.digikey.com/en/products/result?keywords=B3F-1000) (Mouser / TME) | No | Connected to ESP-12F RST line. |
| `J3, J10` | Connector | 7-pin programming header (FTDI/UART) | 1 | Wurth Elektronik | `61300711121` | 1x7, 2.54 mm pitch, straight THT | [DigiKey](https://www.digikey.com/en/products/result?keywords=61300711121) (Mouser / TME) | No | Combines adjacent J3 (1x6) and J10 (1x1 RTS) footprints into one 1x7 strip, or use 61300611121 (1x6) + 1-pin header. |
| `J12` | Connector | 2x20 GPIO/SPI/I2C expansion header | 1 | Samtec | `TSW-120-07-G-D` | 2x20, 2.54 mm pitch, straight THT | [DigiKey](https://www.digikey.com/en/products/detail/samtec-inc/TSW-120-07-G-D/1101257) (Mouser) | Yes | Optional expansion header; compatible with Raspberry Pi-style breakout cables. |
| `J4` | Connector | 1x3 alternative power header | 1 | Wurth Elektronik | `61300311121` | 1x3, 2.54 mm pitch, straight THT | [DigiKey](https://www.digikey.com/en/products/result?keywords=61300311121) (Mouser / TME) | Yes | Optional 3.3V / GND / 5V alternative power input. |
| `J8` | Connector | PS/2 Mini-DIN-6 female socket | 1 | Kycon | `KMDGX-6S-BS` | Mini-DIN-6, 6P, shielded, R/A, THT | [DigiKey](https://www.digikey.com/en/products/result?keywords=KMDGX-6S-BS) (Mouser) | Yes | Optional for Wi-Fi TV firmware; required if using a PS/2 keyboard. |
| `J1` | Connector | MicroSD card slot (push-push) | 1 | ATTEND Technology | `112J-TDAR-R01` | MicroSD, push-push, top SMT, 1.85 mm | [DigiKey](https://www.digikey.com/en/products/result?keywords=112J-TDAR-R01) (TME) | No | Mechanically verified match for Rev.2 Conn_uSDcard (legacy Seeed 320090008 / TF-01) footprint. Backup: https://www.tme.eu/en/katalog/?search=112J-TDAR-R01 |
| `J9` | Connector | Micro-USB-B 5V power receptacle | 1 | TE Connectivity | `2013499-1` | Micro-USB-B, 5P, R/A, SMT + THT shield | [DigiKey](https://www.digikey.com/en/products/result?keywords=2013499-1) (Mouser / TME) | No | 0.65 mm pin pitch, 5.65 mm shield centers, 4.0 mm locator spacing; matches Rev.2 AB2_USB_MICRO_SMD footprint. |
| `J5` | Connector | RCA female jack — Composite Video (Yellow) | 1 | Generic | `RCA-103P / AV-5 (Yellow)` | Single R/A PCB-mount, 3-pin, yellow | [TME](https://www.tme.eu/en/katalog/?search=RCA+PCB+angle) (LCSC / AliExpress) | No | Rev.2 rca:rca footprint: two front signal pins at +/-4.0 mm (2.0 mm drill), rear GND slot at -5.0 mm. Standard RCA-103P / RS-105A geometry. |
| `J7` | Connector | RCA female jack — Mono Audio (Red/White) | 1 | Generic | `RCA-103P / AV-5 (Red/White)` | Single R/A PCB-mount, 3-pin, red/white | [TME](https://www.tme.eu/en/katalog/?search=RCA+PCB+angle) (LCSC / AliExpress) | No | Same Rev.2 rca:rca footprint as J5; red or white insulator recommended for audio. |
| `J6` | Connector | USB Type-A female (PS/2 keyboard adapter) | 1 | TE Connectivity | `292303-1` | USB-A female, R/A, 4P, THT | [DigiKey](https://www.digikey.com/en/products/result?keywords=292303-1) (Mouser / TME) | Yes | NOT a true USB host — D+/D- route to PS2_DAT/PS2_CLK for legacy PS/2-compatible USB keyboards. |
| `J17` | Connector | PlayStation 1/2 controller port (female) | 1 | Cytron / Generic | `CN-PS-F` | 9-pin board-side PS1/PS2 female, 4 mm pitch | [Cytron](https://www.cytron.io/p-ps-connector-female) (RobotShop / AliExpress) | Yes | Matches Rev.2 proprietary 4 mm pitch PSX footprint; not stocked at DigiKey/Mouser/TME. |
| `PCB` | PCB | BASIC Engine Rev.2 bare circuit board | 1 | Custom fab | `BASICENGINE-REV2-PCB` | 2-layer FR4, 85x56 mm, 1.6 mm, 1 oz Cu | [JLCPCB](https://jlcpcb.com/) (PCBWay) | No | Upload hardware/gerbers/basicengine-gerber-rev2.zip unmodified. Source design: https://github.com/uli/basicengine-pcb/tree/master/basicengine_rev2 |

## Assembly & Sourcing Notes

| Topic | Rule / Value | Priority | Details |
| --- | --- | :---: | --- |
| **Global sourcing priority** | `DigiKey / Mouser / TME` | Fixed | All local/regional suppliers have been replaced with global distributors. Specialty parts (J17, bare PCB, RCA jacks) list their verified global sources. |
| **PCB revision** | `Unmodified BASIC Engine Rev.2` | Critical | Do not modify footprints, pads, or drills. Fabricate directly from hardware/gerbers/basicengine-gerber-rev2.zip (85 x 56 mm, 2-layer, 1.6 mm FR4, 1 oz Cu). |
| **R6 silkscreen errata** | `Populate 75 Ohm (NOT 22R)` | Critical | Revision 2 PCB silkscreen mistakenly labels R6 as '22R'. Use a 75 Ohm 1206 resistor (Bourns CR1206-FX-75R0ELF) for proper composite video termination. |
| **C3 / C4 load capacitors** | `56 pF C0G/NP0` | Critical | Use 56 pF 1206 C0G/NP0 capacitors for Y1 crystal loading (Yageo CC1206JKNPOCBN560). |
| **Y1 NTSC crystal** | `3.579545 MHz HC49/U` | Critical | The Wi-Fi TV firmware defaults to NTSC mode using the 3.579545 MHz colorburst crystal (Wurth 830003056B). |
| **U1 VS23S010D-L availability** | `Order 2 pcs if possible` | High | VS23S010D-L is the most specialized IC on the board and can experience periodic stock shortages. TME and VLSI Webstore are the primary global sources. |
| **U3 PCF8575 lifecycle** | `Use TI PCF8575DBR for new builds` | High | The reference build uses NXP PCF8575TS/1,118, which is obsolete/NRND at several distributors. TI PCF8575DBR is an active pin-compatible SSOP-24 drop-in. |
| **J3 + J10 programming header** | `Contiguous 7-pin 2.54 mm row` | Important | J3 (1x6) sits immediately adjacent to J10 (1x1 RTS). Populate with a single 1x7 header (61300711121) or 1x6 + 1x1. Leave J3-4 (VCC) and J3-5 (CTS) unconnected when flashing. |
| **FTDI logic level** | `3.3 V ONLY` | Critical | Always set your FTDI / USB-to-UART jumper to 3.3 V. Power the board via Micro-USB (J9) rather than the FTDI VCC pin. |
| **J6 USB-A port warning** | `PS/2 signaling only` | Info | J6 is NOT a USB host port. Its D+/D- lines connect to the ESP-12F PS/2 clock/data pins for keyboards that support passive PS/2 fallback. |

## Connector Mechanical Verification

| RefDes | Function | Selected Part | Confidence | Mechanical Check | Supplier | Status |
| --- | --- | --- | :---: | --- | --- | :---: |
| `J1` | MicroSD card slot | `ATTEND 112J-TDAR-R01` | Very High | Push-push top-mount SMT, 1.85 mm height; matches Rev.2 Conn_uSDcard (legacy Seeed 320090008 / TF-01) pads. | [DigiKey / TME](https://www.digikey.com/en/products/result?keywords=112J-TDAR-R01) | Required |
| `J9` | Micro-USB-B 5V power | `TE Connectivity 2013499-1` | Very High | 0.65 mm signal pitch, 5.65 mm THT shield centers, 4.0 mm locator spacing; matches Rev.2 AB2_USB_MICRO_SMD. | [DigiKey / Mouser / TME](https://www.digikey.com/en/products/result?keywords=2013499-1) | Required |
| `J8` | PS/2 Mini-DIN-6 | `Kycon KMDGX-6S-BS` | High | Fully shielded right-angle Mini-DIN-6; matches Rev.2 J8 electrical and mechanical anchor centers. | [DigiKey / Mouser](https://www.digikey.com/en/products/result?keywords=KMDGX-6S-BS) | Optional |
| `J5` | RCA video (yellow) | `RCA-103P / AV-5 (Yellow)` | High | Rev.2 rca:rca footprint: signal pins at +/-4.0 mm (2.0 mm drill), rear GND slot at -5.0 mm (0.9x2.3 mm oval). | [TME / LCSC / AliExpress](https://www.tme.eu/en/katalog/?search=RCA+PCB+angle) | Required |
| `J7` | RCA audio (red/white) | `RCA-103P / AV-5 (Red/White)` | High | Identical Rev.2 rca:rca footprint to J5. | [TME / LCSC / AliExpress](https://www.tme.eu/en/katalog/?search=RCA+PCB+angle) | Required |
| `J6` | USB-A (PS/2 keyboard) | `TE Connectivity 292303-1` | High | Right-angle THT USB Type-A female matching legacy KiCad Connect:USB_A footprint. | [DigiKey / Mouser / TME](https://www.digikey.com/en/products/result?keywords=292303-1) | Optional |
| `J17` | PS1/PS2 controller port | `Cytron CN-PS-F` | High | Proprietary 9-contact Sony PS1/PS2 board-side female receptacle, 4 mm pitch. | [Cytron / RobotShop](https://www.cytron.io/p-ps-connector-female) | Optional |
