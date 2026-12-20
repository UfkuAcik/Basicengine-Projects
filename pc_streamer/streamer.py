#!/usr/bin/env python3
"""Convert video/audio with FFmpeg and stream native VS23S010 packets."""

from __future__ import annotations

import argparse
import ctypes
import ipaddress
import math
import os
import queue
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Optional, Sequence

import numpy as np

WIDTH = 256
HEIGHT = 192
VIDEO_PACKET_TYPE = 0x04
AUDIO_PACKET_TYPE = 0x02
KEYFRAME_INTERVAL = 15
AUDIO_SAMPLE_RATE = 8000
AUDIO_PACKET_SAMPLES = 256
AUDIO_PACKET_SECONDS = AUDIO_PACKET_SAMPLES / AUDIO_SAMPLE_RATE
AUDIO_UDP_PORT = 5001

# Default NTSC palette used by the VS23S010 video output.
NTSC_PALETTE = np.frombuffer(
    bytes.fromhex(
        "0000001B22203644405266608DA6A7A9C8C7C4EAE7E0FFFF"
        "000E100031301353502E757069B5B784D7D7A0FAF7BBFFFF"
        "001E200040400062600A858044C4C760E7E77BFFFF97FFFF"
        "002D3000505000727000949020D4D73BF6F757FFFF72FFFF"
        "91003FAD005FC8007FE4109FFF50E6FF72FFFF94FFFFB7FF"
        "6D004F88006FA4008FBF1FAFFA5FF6FF81FFFFA4FFFFC6FF"
        "48005F64007F7F0C9F9B2FBFD56EFFF191FFFFB3FFFFD5FF"
        "24006F3F008F5B1CAF763ECFB17EFFCCA0FFE8C3FFFFE5FF"
        "0000821C08A2382AC2534DE28D8CFFA9AFFFC4D1FFE0F3FF"
        "0000920017B2133AD22E5CF2699CFF84BEFFA0E0FFBBFFFF"
        "0005A20027C20049E20A6BFF44ABFF60CEFF7BF0FF97FFFF"
        "0014B20036D20059F2007BFF20BBFF3BDDFF57FFFF72FFFF"
        "9100C1AD00E1C800FFE400FFFF36FFFF59FFFF7BFFFF9DFF"
        "6D00D18800F1A400FFBF06FFFA46FFFF68FFFF8AFFFFADFF"
        "4800E16400FF7F00FF9B15FFD555FFF178FFFF9AFFFFBCFF"
        "2400F13F00FF5B03FF7625FFB165FFCC87FFE8A9FFFFCCFF"
        "0032001B54003676005299008CD800A8FB00C3FF00DFFF04"
        "0041000063001286002DA80068E80083FF009FFF00BAFF15"
        "00510000730000950009B80043F7005FFF007AFF0596FF25"
        "00600000820000A50000C7001FFF003AFF0056FF1571FF35"
        "900000AC0000C72000E34300FF8200FFA503FFC723FFE943"
        "6C0000870D00A33000BE5200F99200FFB414FFD634FFF954"
        "470000631D007E3F009A6100D4A104F0C424FFE644FFFF64"
        "230A003E2C005A4F00757100B0B114CBD334E6F554FFFF74"
        "0019001B3B00365D00527F008CBF27A8E147C3FF67DFFF87"
        "002800004A00126C002D8F0068CF3783F1579FFF77BAFF97"
        "003700005A00007C00099E0043DE475FFF677AFF8796FFA7"
        "004700006900008B0000AE101FED573AFF7756FF9771FFB7"
        "900000AC0000C70700E3291EFF6966FF8B86FFAEA6FFD0C6"
        "6C0000870000A3160FBE392FF97976FF9B96FFBDB6FFDFD6"
        "4700006304007E261F9A483FD48886F0AAA6FFCDC6FFEFE6"
        "2300003E130F5A352F75584FB09796CBBAB6E6DCD6FFFEF6"
    ),
    dtype=np.uint8,
).reshape((256, 3))

BAYER_4X4 = np.array(
    [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]],
    dtype=np.float32,
)


def load_or_create_lut() -> np.ndarray:
    """Load the cached RGB555-to-palette LUT or build it once."""
    cache_path = Path(__file__).resolve().with_name("ntsc_lut.npy")
    try:
        lut = np.load(cache_path, allow_pickle=False)
        if lut.shape == (32, 32, 32) and lut.dtype == np.uint8:
            return lut
    except (EOFError, OSError, ValueError):
        pass

    levels = np.arange(32, dtype=np.uint16)
    grid = np.stack(np.meshgrid(levels, levels, levels, indexing="ij"), axis=-1)
    rgb555 = ((grid * 255 + 15) // 31).astype(np.int16).reshape((-1, 3))
    palette = NTSC_PALETTE.astype(np.int32)
    lut_flat = np.empty(32 * 32 * 32, dtype=np.uint8)
    for offset in range(0, len(rgb555), 1024):
        colors = rgb555[offset : offset + 1024].astype(np.int32)
        delta = colors[:, None, :] - palette[None, :, :]
        distances = np.sum(delta * delta, axis=2)
        lut_flat[offset : offset + len(colors)] = np.argmin(distances, axis=1)

    lut = lut_flat.reshape((32, 32, 32))
    temporary_path = cache_path.with_name(cache_path.name + ".tmp")
    with temporary_path.open("wb") as cache_file:
        np.save(cache_file, lut, allow_pickle=False)
    os.replace(temporary_path, cache_path)
    return lut


def convert_frame(
    rgb_bytes: bytes, lut: np.ndarray, dither_strength: float
) -> np.ndarray:
    frame = np.frombuffer(rgb_bytes, dtype=np.uint8).reshape((HEIGHT, WIDTH, 3))
    if dither_strength > 0:
        adjustment = (BAYER_4X4 - 7.5) * (4.0 / 16.0) * dither_strength
        dither_map = np.tile(adjustment, (HEIGHT // 4, WIDTH // 4))
        frame = np.clip(
            frame.astype(np.float32) + dither_map[:, :, None],
            0,
            255,
        ).astype(np.uint8)
    red = frame[:, :, 0] >> 3
    green = frame[:, :, 1] >> 3
    blue = frame[:, :, 2] >> 3
    return lut[red, green, blue]


def encode_row_rle(row: bytes) -> bytes:
    """Encode one 256-byte palette-index row using the stream byte-RLE."""
    encoded = bytearray()
    offset = 0
    while offset < len(row):
        run_length = 1
        while (
            offset + run_length < len(row)
            and row[offset + run_length] == row[offset]
            and run_length < 129
        ):
            run_length += 1
        if run_length >= 3:
            encoded.extend((run_length + 126, row[offset]))
            offset += run_length
            continue

        literal_start = offset
        offset += run_length
        while offset < len(row) and offset - literal_start < 128:
            next_run = 1
            while (
                offset + next_run < len(row)
                and row[offset + next_run] == row[offset]
                and next_run < 3
            ):
                next_run += 1
            if next_run >= 3:
                break
            offset += min(next_run, 128 - (offset - literal_start))
        literal_length = offset - literal_start
        encoded.append(literal_length - 1)
        encoded.extend(row[literal_start:offset])
    return bytes(encoded)


def encode_video_packet(
    pixels: np.ndarray,
    previous_pixels: Optional[np.ndarray],
    frame_id: int,
    keyframe: bool,
) -> bytes:
    """Create one frame-end packet containing changed row records."""
    payload = bytearray()
    for row_y in range(HEIGHT):
        row = pixels[row_y].tobytes()
        if not keyframe and np.array_equal(
            pixels[row_y], previous_pixels[row_y]
        ):
            continue
        compressed = encode_row_rle(row)
        payload.extend((row_y, len(compressed) & 0xFF, len(compressed) >> 8))
        payload.extend(compressed)
    if len(payload) > 0xFFFF:
        raise ValueError("compressed video frame exceeds the TCP packet limit")
    return bytes(
        (
            VIDEO_PACKET_TYPE,
            frame_id & 0xFF,
            0x01,
            len(payload) & 0xFF,
            (len(payload) >> 8) & 0xFF,
        )
    ) + payload


def read_exact(stream, byte_count: int, allow_partial: bool = False) -> Optional[bytes]:
    buffer = bytearray()
    while len(buffer) < byte_count:
        chunk = stream.read(byte_count - len(buffer))
        if not chunk:
            if not buffer:
                return None
            if allow_partial:
                return bytes(buffer)
            raise EOFError("FFmpeg ended in the middle of a raw video frame")
        buffer.extend(chunk)
    return bytes(buffer)


def scale_filter(no_eq: bool = False) -> str:
    filters = (
        "scale=256:192:force_original_aspect_ratio=decrease:flags=lanczos,"
        "pad=256:192:(ow-iw)/2:(oh-ih)/2,setsar=1"
    )
    if not no_eq:
        filters += ",eq=contrast=1.06:saturation=1.15"
    return filters + ",unsharp=5:5:0.35:3:3:0.0"


def video_command(args: argparse.Namespace) -> list[str]:
    command = [args.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
    if args.source == "screen":
        command.extend(["-f", "gdigrab", "-framerate", str(args.fps), "-i", "desktop"])
    else:
        if args.loop:
            command.extend(["-stream_loop", "-1"])
        if args.start_sec > 0:
            command.extend(["-ss", str(args.start_sec)])
        command.extend(["-re", "-i", args.source])
    command.extend(
        [
            "-an",
            "-vf",
            "fps={},".format(args.fps) + scale_filter(args.no_eq),
            "-pix_fmt",
            "rgb24",
            "-f",
            "rawvideo",
            "pipe:1",
        ]
    )
    return command


def audio_command(
    args: argparse.Namespace,
    capture_format: Optional[tuple[int, int]] = None,
) -> list[str]:
    command = [args.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
    if args.source == "screen":
        if capture_format is None:
            raise ValueError("screen audio requires an open WASAPI loopback stream")
        sample_rate, channels = capture_format
        command.extend(
            [
                "-f", "s16le",
                "-ar", str(sample_rate),
                "-ac", str(channels),
                "-i", "pipe:0",
            ]
        )
    else:
        if args.loop:
            command.extend(["-stream_loop", "-1"])
        if args.start_sec > 0:
            command.extend(["-ss", str(args.start_sec)])
        command.extend(["-re", "-i", args.source])
    if not args.raw_audio:
        command.extend(["-af", "highpass=f=80,lowpass=f=3400,dynaudnorm=f=150:g=15"])
    command.extend(
        [
            "-vn",
            "-ac",
            "1",
            "-ar",
            str(AUDIO_SAMPLE_RATE),
            "-c:a",
            "pcm_u8",
            "-f",
            "u8",
            "pipe:1",
        ]
    )
    return command


def open_wasapi_loopback(
    device_name: str,
) -> tuple[object, object, int, int, int]:
    """Open the selected Windows playback device for loopback capture."""
    if sys.platform != "win32":
        raise RuntimeError("Live desktop audio capture is supported on Windows only.")
    try:
        import pyaudiowpatch as pyaudio
    except ImportError as error:
        raise RuntimeError(
            "Live desktop audio requires PyAudioWPatch. Run starter.bat to install it."
        ) from error

    audio = pyaudio.PyAudio()
    try:
        if device_name.casefold() == "default":
            device = audio.get_default_wasapi_loopback()
        else:
            matches = [
                item
                for item in audio.get_loopback_device_info_generator()
                if device_name.casefold() in str(item["name"]).casefold()
            ]
            if not matches:
                raise ValueError(
                    "No WASAPI loopback device matches {!r}. Run `python -m pyaudiowpatch` "
                    "to list available devices.".format(device_name)
                )
            device = matches[0]

        channels = min(2, int(device["maxInputChannels"]))
        sample_rate = int(float(device["defaultSampleRate"]))
        if channels < 1 or sample_rate < 1:
            raise ValueError("The selected Windows audio device has no usable input format.")
        frames_per_buffer = max(256, sample_rate // 100)
        stream = audio.open(
            format=pyaudio.paInt16,
            channels=channels,
            rate=sample_rate,
            input=True,
            input_device_index=int(device["index"]),
            frames_per_buffer=frames_per_buffer,
        )
        return audio, stream, sample_rate, channels, frames_per_buffer
    except Exception as error:
        audio.terminate()
        if isinstance(error, RuntimeError):
            raise
        raise RuntimeError("Could not open Windows audio loopback: {}".format(error)) from error


def audio_capture_feeder(
    process: subprocess.Popen,
    capture_stream,
    frames_per_buffer: int,
    stop_event: threading.Event,
    errors: queue.Queue,
) -> None:
    """Feed raw WASAPI samples into FFmpeg for the existing audio filters."""
    try:
        while not stop_event.is_set():
            samples = capture_stream.read(
                frames_per_buffer,
                exception_on_overflow=False,
            )
            if not samples:
                continue
            if process.stdin is None:
                raise RuntimeError("FFmpeg audio input pipe was not opened.")
            process.stdin.write(samples)
    except Exception as error:
        if not stop_event.is_set():
            errors.put(
                RuntimeError("Windows desktop audio capture stopped: {}".format(error))
            )
            stop_event.set()
    finally:
        if process.stdin is not None:
            try:
                process.stdin.close()
            except (OSError, ValueError):
                pass


def ffmpeg_error(process: subprocess.Popen, label: str) -> RuntimeError:
    try:
        _, error_output = process.communicate(timeout=2)
    except subprocess.TimeoutExpired:
        process.kill()
        _, error_output = process.communicate()
    details = error_output.decode("utf-8", errors="replace").strip()
    message = "{} FFmpeg process failed (exit code {})".format(
        label, process.returncode
    )
    if details:
        message += ": " + details
    return RuntimeError(message)


class StreamStats:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.frames = 0
        self.bytes_sent = 0
        self.video_bytes_sent = 0
        self.raw_video_bytes = 0
        self.audio_packets = 0
        self.interval_started = time.monotonic()

    def start(self) -> None:
        with self.lock:
            self.frames = 0
            self.bytes_sent = 0
            self.video_bytes_sent = 0
            self.raw_video_bytes = 0
            self.audio_packets = 0
            self.interval_started = time.monotonic()

    def video_packet(self, byte_count: int, raw_byte_count: int) -> None:
        with self.lock:
            self.bytes_sent += byte_count
            self.video_bytes_sent += byte_count
            self.raw_video_bytes += raw_byte_count

    def video_frame(self) -> None:
        with self.lock:
            self.frames += 1

    def audio_packet(self, byte_count: int) -> None:
        with self.lock:
            self.bytes_sent += byte_count
            self.audio_packets += 1

    def report_if_due(self, force: bool = False) -> None:
        now = time.monotonic()
        with self.lock:
            elapsed = now - self.interval_started
            if not force and elapsed < 2.0:
                return
            if elapsed <= 0:
                return
            fps = self.frames / elapsed
            kb_per_second = self.bytes_sent / 1024.0 / elapsed
            compressed_kb_per_second = self.video_bytes_sent / 1024.0 / elapsed
            compression_ratio = (
                self.video_bytes_sent / self.raw_video_bytes
                if self.raw_video_bytes
                else 0.0
            )
            audio_packets_per_second = self.audio_packets / elapsed
            self.frames = 0
            self.bytes_sent = 0
            self.video_bytes_sent = 0
            self.raw_video_bytes = 0
            self.audio_packets = 0
            self.interval_started = now
        print(
            "FPS={:.1f}  compressed_KB/s={:.1f}  total_KB/s={:.1f}  "
            "video_ratio={:.1%}  audio={:.1f} pkt/s".format(
                fps,
                compressed_kb_per_second,
                kb_per_second,
                compression_ratio,
                audio_packets_per_second,
            ),
            flush=True,
        )


def enable_windows_timer_resolution() -> Optional[object]:
    if sys.platform != "win32":
        return None
    try:
        winmm = ctypes.WinDLL("winmm")
        if winmm.timeBeginPeriod(1) == 0:
            return winmm
    except (AttributeError, OSError):
        return None
    return None


def wait_until(target_time: float, stop_event: Optional[threading.Event] = None) -> None:
    while True:
        remaining = target_time - time.perf_counter()
        if remaining <= 0:
            return
        if stop_event is not None and stop_event.is_set():
            return
        if remaining > 0.002:
            time.sleep(remaining - 0.001)
        else:
            while time.perf_counter() < target_time:
                if stop_event is not None and stop_event.is_set():
                    return


def audio_sender(
    process: subprocess.Popen,
    audio_socket: socket.socket,
    stats: StreamStats,
    stop_event: threading.Event,
    errors: queue.Queue,
) -> None:
    sequence = 0
    next_send = time.perf_counter()
    try:
        while not stop_event.is_set():
            samples = read_exact(
                process.stdout, AUDIO_PACKET_SAMPLES, allow_partial=True
            )
            if samples is None:
                if process.wait() != 0:
                    raise ffmpeg_error(process, "Audio")
                return
            if len(samples) < AUDIO_PACKET_SAMPLES:
                samples += bytes([128]) * (AUDIO_PACKET_SAMPLES - len(samples))
            if stop_event.is_set():
                return
            packet = bytes(
                (
                    AUDIO_PACKET_TYPE,
                    sequence,
                    len(samples) & 0xFF,
                    (len(samples) >> 8) & 0xFF,
                )
            ) + samples
            sent = audio_socket.send(packet)
            if sent != len(packet):
                raise ConnectionError(
                    "UDP audio packet was sent incompletely ({} of {} bytes)".format(
                        sent, len(packet)
                    )
                )
            stats.audio_packet(len(packet))
            sequence = (sequence + 1) & 0xFF
            next_send += AUDIO_PACKET_SECONDS
            wait_until(next_send, stop_event)
    except Exception as error:
        if not stop_event.is_set():
            errors.put(error)
            stop_event.set()


def send_tcp_packet(
    stream_socket: socket.socket, packet: bytes
) -> None:
    try:
        stream_socket.sendall(packet)
    except OSError as error:
        raise ConnectionError("TCP stream disconnected: {}".format(error)) from error


def parse_port(value: str) -> int:
    try:
        port = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("port must be an integer") from error
    if not 1 <= port <= 65535:
        raise argparse.ArgumentTypeError("port must be between 1 and 65535")
    return port


def parse_fps(value: str) -> float:
    try:
        fps = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("FPS must be a number") from error
    if not 8 <= fps <= 20:
        raise argparse.ArgumentTypeError("FPS must be between 8 and 20")
    return fps


def parse_dither_strength(value: str) -> float:
    try:
        strength = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError(
            "dither strength must be a number"
        ) from error
    if not 0.0 <= strength <= 1.0:
        raise argparse.ArgumentTypeError(
            "dither strength must be between 0.0 and 1.0"
        )
    return strength


def parse_start_sec(value: str) -> float:
    try:
        start_sec = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError(
            "start time must be a number"
        ) from error
    if not math.isfinite(start_sec) or start_sec < 0:
        raise argparse.ArgumentTypeError(
            "start time must be a finite number greater than or equal to zero"
        )
    return start_sec


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ip", required=True, help="ESP8266 IPv4 address")
    parser.add_argument("--source", required=True, help="video file path or 'screen'")
    parser.add_argument(
        "--start-sec",
        type=parse_start_sec,
        default=0.0,
        help="start playback at this input time in seconds (default: 0)",
    )
    parser.add_argument(
        "--fps", type=parse_fps, default=15.0, help="8-20 FPS (default: 15)"
    )
    parser.add_argument("--video-port", type=parse_port, default=5000, help="ESP TCP port (default: 5000)")
    parser.add_argument(
        "--dither-strength",
        type=parse_dither_strength,
        default=0.5,
        help="4x4 Bayer dithering strength from 0.0 to 1.0 (default: 0.5)",
    )
    parser.add_argument(
        "--no-dither",
        action="store_true",
        help="disable dithering (same as --dither-strength 0)",
    )
    parser.add_argument(
        "--no-eq",
        action="store_true",
        help="disable the default video contrast/saturation preset",
    )
    parser.add_argument("--no-audio", action="store_true", help="disable audio capture")
    parser.add_argument(
        "--raw-audio",
        action="store_true",
        help="send audio without the default audio filter",
    )
    parser.add_argument(
        "--loop",
        action="store_true",
        help="loop file sources continuously (ignored for --source screen)",
    )
    parser.add_argument(
        "--audio-device",
        default="default",
        help="WASAPI loopback device name for --source screen (default: Windows default)",
    )
    parser.add_argument("--ffmpeg", default="ffmpeg", help="FFmpeg executable (default: ffmpeg)")
    args = parser.parse_args(argv)
    try:
        ipaddress.IPv4Address(args.ip)
    except ipaddress.AddressValueError as error:
        parser.error("--ip must be a valid IPv4 address: {}".format(error))
    return args


def run(args: argparse.Namespace) -> None:
    if args.source != "screen" and not Path(args.source).is_file():
        raise FileNotFoundError("source video does not exist: {}".format(args.source))
    ffmpeg_path = shutil.which(args.ffmpeg)
    if ffmpeg_path is None:
        raise FileNotFoundError(
            "FFmpeg was not found; install it and add ffmpeg.exe to PATH, "
            "or pass --ffmpeg with its full path"
        )
    args.ffmpeg = ffmpeg_path

    if args.source != "screen" and not args.no_audio:
        audio_probe = subprocess.run(
            [
                args.ffmpeg,
                "-hide_banner",
                "-loglevel",
                "error",
                "-nostdin",
                "-i",
                args.source,
                "-map",
                "0:a:0",
                "-frames:a",
                "1",
                "-f",
                "null",
                "-",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=False,
        )
        probe_error = audio_probe.stderr.decode("utf-8", errors="replace")
        if audio_probe.returncode != 0:
            if "matches no streams" in probe_error.lower():
                print(
                    "Warning: source has no audio stream; continuing without audio."
                )
                args.no_audio = True
            else:
                raise RuntimeError(
                    "Could not inspect source audio: {}".format(probe_error.strip())
                )

    lut = load_or_create_lut()
    video_process = None
    audio_process = None
    audio_thread = None
    audio_capture_thread = None
    audio_capture = None
    stop_event = threading.Event()
    errors = queue.Queue()
    stats = StreamStats()
    timer_library = enable_windows_timer_resolution()
    destination_ip = str(ipaddress.IPv4Address(args.ip))
    stream_socket = None
    audio_socket = None

    try:
        try:
            stream_socket = socket.create_connection(
                (destination_ip, args.video_port), timeout=10
            )
        except OSError as error:
            raise ConnectionError(
                "could not connect to ESP at {}:{}: {}".format(
                    destination_ip, args.video_port, error
                )
            ) from error
        stream_socket.settimeout(None)
        stream_socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

        video_process = subprocess.Popen(
            video_command(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )
        if not args.no_audio:
            capture_format = None
            if args.source == "screen":
                audio_capture = open_wasapi_loopback(args.audio_device)
                capture_format = (audio_capture[2], audio_capture[3])
            audio_process = subprocess.Popen(
                audio_command(args, capture_format),
                stdin=subprocess.PIPE if audio_capture is not None else None,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            audio_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            audio_socket.connect((destination_ip, AUDIO_UDP_PORT))

        stats.start()
        if audio_process is not None:
            if audio_capture is not None:
                audio_capture_thread = threading.Thread(
                    target=audio_capture_feeder,
                    args=(
                        audio_process,
                        audio_capture[1],
                        audio_capture[4],
                        stop_event,
                        errors,
                    ),
                    name="desktop-audio-capture",
                    daemon=True,
                )
                audio_capture_thread.start()
            audio_thread = threading.Thread(
                target=audio_sender,
                args=(
                    audio_process,
                    audio_socket,
                    stats,
                    stop_event,
                    errors,
                ),
                name="audio-sender",
                daemon=True,
            )
            audio_thread.start()

        frame_id = 0
        frame_number = 0
        previous_pixels = None
        frame_bytes = WIDTH * HEIGHT * 3
        while not stop_event.is_set():
            raw_frame = read_exact(video_process.stdout, frame_bytes)
            if raw_frame is None:
                if video_process.wait() != 0:
                    raise ffmpeg_error(video_process, "Video")
                break

            dither_strength = 0.0 if args.no_dither else args.dither_strength
            pixels = convert_frame(
                raw_frame, lut, dither_strength
            )
            keyframe = previous_pixels is None or (
                frame_number % KEYFRAME_INTERVAL == 0
            )
            packet = encode_video_packet(
                pixels, previous_pixels, frame_id, keyframe
            )
            if not stop_event.is_set():
                send_tcp_packet(stream_socket, packet)
                stats.video_packet(len(packet), pixels.size)
                previous_pixels = pixels.copy()
            if not stop_event.is_set():
                stats.video_frame()
                frame_id = (frame_id + 1) & 0xFF
                frame_number += 1
            stats.report_if_due()

        if not errors.empty():
            raise errors.get()
        stop_event.set()
        stats.report_if_due(force=True)
    finally:
        stop_event.set()
        if audio_process is not None and audio_process.poll() is None:
            audio_process.terminate()
        if audio_capture is not None:
            try:
                audio_capture[1].stop_stream()
            except Exception:
                pass
            try:
                audio_capture[1].close()
            except Exception:
                pass
            try:
                audio_capture[0].terminate()
            except Exception:
                pass
        if video_process is not None and video_process.poll() is None:
            video_process.terminate()
        if stream_socket is not None:
            try:
                stream_socket.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            stream_socket.close()
        if audio_socket is not None:
            audio_socket.close()
        if audio_thread is not None:
            audio_thread.join(timeout=3)
        if audio_capture_thread is not None:
            audio_capture_thread.join(timeout=3)
        for process in (audio_process, video_process):
            if process is not None:
                for pipe in (process.stdout, process.stderr):
                    if pipe is not None:
                        pipe.close()
                if process.poll() is None:
                    process.kill()
                    process.wait()
        if timer_library is not None:
            timer_library.timeEndPeriod(1)
        print()


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    try:
        run(args)
    except ConnectionError as error:
        print("Warning: {}".format(error), file=sys.stderr)
        return 1
    except (FileNotFoundError, RuntimeError, EOFError, OSError) as error:
        print("Error: {}".format(error), file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nStopped.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
