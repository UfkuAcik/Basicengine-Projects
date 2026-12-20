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

The desktop GUI converts frames to 256 x 192 palette-indexed video at 15 FPS
and sends changed rows using Delta+RLE encoding over TCP port 5000. The
command-line streamer supports 8–20 FPS. Optional mono audio is sent as 8 kHz
unsigned 8-bit PCM over UDP port 5001. The receiver maps those samples to its
5-bit PWM audio output. The audio cleanup option applies an 80 Hz high-pass,
a 3.4 kHz low-pass, and dynamic volume normalization before that conversion.

For Live Desktop, Windows system audio is captured through WASAPI loopback by
PyAudioWPatch and passed to FFmpeg for filtering and resampling. Video files
continue to use FFmpeg for both video and audio processing.

### Image Presets

- **Text & UI** disables dithering and the contrast/saturation boost. Mild
  sharpening remains enabled.
- **Balanced** uses 35% dithering with the contrast/saturation boost.
- **Color Gradients** uses 50% dithering with the same contrast/saturation
  boost to smooth more color transitions.

## Screenshots

### TV Capture

![TV capture](docs/screenshots/tv_capture.png)

Video source credit: "4K HDR 60FPS Dolby Vision - The Most Advanced Animals Watching Experience Yet! (2160p_60fps_AV1-128kbit_AAC)"

### Streamer Interface

![BASIC Engine Wi-Fi TV Streamer interface](docs/screenshots/gui_preview.png)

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
   environment, installs missing Python packages (including PyAudioWPatch for
   Live Desktop audio), and opens the GUI.
7. Enter the receiver IP address, select a video file or Live Desktop, choose
   an image preset, and select **Start Stream**. Video streams at 15 FPS.

For manual command-line use, install the packages from
`pc_streamer/requirements.txt` and run `python pc_streamer/streamer.py --help`.
