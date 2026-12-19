# BASIC Engine Wi-Fi TV

BASIC Engine Wi-Fi TV streams desktop or video-file content to a BASIC Engine
video receiver built around an ESP-12F and a VS23S010 video chip. The PC
streamer converts video to the receiver's native NTSC palette and sends
compressed frames over Wi-Fi, with optional low-bandwidth audio.

## Hardware

- BASIC Engine with an ESP-12F Wi-Fi module
- VS23S010 configured for NTSC composite video output
- I2S audio output using the receiver's 5-bit PWM audio path
- A PC running Windows 10 or later, Python 3, and FFmpeg

## Architecture

The PC streamer converts frames to 256 x 192 palette-indexed video and sends
changed rows using Delta+RLE encoding over TCP port 5000. Optional mono audio
is sent as 8 kHz unsigned 8-bit PCM over UDP port 5001 and converted to the
receiver's 5-bit I2S output. The ESP8266 writes decoded frames to VS23S010
video memory and services video and audio concurrently.

## Screenshots

### TV Capture

![TV capture](docs/screenshots/tv_capture.png)

Video source credit: "4K HDR 60FPS Dolby Vision - The Most Advanced Animals Watching Experience Yet! (2160p_60fps_AV1-128kbit_AAC)"

### GUI Preview

![GUI preview](docs/screenshots/gui_preview.png)

Add a screenshot of the desktop interface at `docs/screenshots/gui_preview.png`.

## Setup

1. Install PlatformIO Core or the PlatformIO IDE extension.
2. Copy `src/wifi_config.example.h` to `src/wifi_config.h` and set your Wi-Fi
   network name and password. The local configuration file is ignored by Git.
3. Connect the ESP-12F receiver to the configured Wi-Fi network. The example
   uses station mode; set `WIFI_USE_AP` to `1` in your local configuration to
   use the receiver's access point mode instead.
4. Build and upload the firmware from the project root:

   ```text
   pio run
   pio run --target upload
   ```

5. Connect the PC to the same network and install FFmpeg with `ffmpeg` and
   `ffprobe` available on `PATH`.
6. Double-click `pc_streamer/starter.bat`. It creates a local virtual
   environment, installs missing Python packages, and opens the GUI.
7. Enter the receiver IP address, select a video file or Live Desktop, adjust
   the stream settings, and select **Start Stream**.

For manual command-line use, install the packages from
`pc_streamer/requirements.txt` and run `python pc_streamer/streamer.py --help`.
