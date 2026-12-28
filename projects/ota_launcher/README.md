# Base OTA & MicroSD Multi-App Launcher (`ota_launcher`)

Flash this lightweight base firmware **once via FTDI**, and every other BASIC Engine project (`wifi_tv`, `hw_test`, `bench_suite`, `retro_game`, `tv_terminal`) can then be installed and switched **wirelessly over Wi-Fi** or **offline directly from MicroSD `/fw/*.bin`** with zero FTDI cabling.

## Features

- **MicroSD Offline Multi-App Switcher (`/fw/*.bin`):** Copy compiled `.bin` files from the GitHub Releases page (or `basicengine_sd_fw_pack_*.zip`) into `/fw/` on a FAT32 MicroSD card. On boot (or after pressing `F12` in any project), press **`1–9`** on the PS/2 keyboard to flash and boot any app offline with a live TV progress bar.
- **Web Portal with Save-to-SD (`http://<IP>/`):** Lists all `/fw/*.bin` images on the MicroSD card for one-click browser flashing, allows new `.bin` files to be uploaded **and automatically saved to `/fw/`**, and keeps `/update` available.
- **Always-Ready `ArduinoOTA`:** Shares the Wi-Fi credentials saved in EEPROM by `wifi_tv` (`magic 0xBE202602`), falling back to SoftAP **`BasicEngine-OTA`** (`192.168.4.1`, password `basicengine`) if none are stored.
- **Low-Friction Return:** Pressing **`F12`** in any other monorepo project (`wifi_tv`, `hw_test`, `bench_suite`, `retro_game`, `tv_terminal`) enters this exact same launcher.

## Controls

<div align="center">

| Key | Action |
| :---: | --- |
| `1–9` | Flash corresponding MicroSD `/fw/*.bin` image offline |
| `R` | Rescan MicroSD card for newly added `.bin` files |
| `Esc` | Reboot |

</div>

## First-Time FTDI Flash

```powershell
pio run -e ota_launcher --target upload --upload-port COM7
```
