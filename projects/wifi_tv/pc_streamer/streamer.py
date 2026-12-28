#!/usr/bin/env python3
"""Convert video/audio and stream optimized Delta+RLE packets to BASIC Engine."""

from __future__ import annotations

import argparse
import ctypes
import ipaddress
import json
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
from typing import Optional, Sequence, Union

import numpy as np

WIDTH = 256
HEIGHT = 192
VIDEO_PACKET_TYPE = 0x04
CONTROL_PACKET_TYPE = 0x05
AUDIO_PACKET_TYPE = 0x02

VIDEO_FLAG_FRAME_END = 0x01
VIDEO_FLAG_SINGLE_BUFFER = 0x02

CTRL_HUD = 0x01
CTRL_PATTERN = 0x02
CTRL_SPI_MHZ = 0x03
CTRL_PAL_MODE = 0x04
CTRL_TELEM_PORT = 0x05
CTRL_RESET_SCREEN = 0x06

AUDIO_SAMPLE_RATE = 8000
AUDIO_PACKET_SAMPLES = 256
AUDIO_PACKET_SECONDS = AUDIO_PACKET_SAMPLES / AUDIO_SAMPLE_RATE
AUDIO_UDP_PORT = 5001
TELEMETRY_UDP_PORT = 5002
DEFAULT_HOSTNAME = "basicengine.local"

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
_DITHER_BASE = np.tile((BAYER_4X4 - 7.5) * (48.0 / 16.0), (HEIGHT // 4, WIDTH // 4))


def _srgb_to_lab(rgb: np.ndarray) -> np.ndarray:
    """Convert uint8/float sRGB array (..., 3) to CIE Lab (D65) in pure NumPy."""
    c = rgb.astype(np.float32) / 255.0
    linear = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    # sRGB to XYZ (D65)
    m = np.array(
        [
            [0.4124564, 0.3575761, 0.1804375],
            [0.2126729, 0.7151522, 0.0721750],
            [0.0193339, 0.1191920, 0.9503041],
        ],
        dtype=np.float32,
    )
    xyz = linear @ m.T
    ref = np.array([0.95047, 1.00000, 1.08883], dtype=np.float32)
    t = xyz / ref
    delta = 6.0 / 29.0
    f = np.where(t > delta**3, np.cbrt(t), t / (3.0 * delta**2) + 4.0 / 29.0)
    l_star = 116.0 * f[..., 1] - 16.0
    a_star = 500.0 * (f[..., 0] - f[..., 1])
    b_star = 200.0 * (f[..., 1] - f[..., 2])
    return np.stack((l_star, a_star, b_star), axis=-1)


def load_or_create_lut(perceptual_lab: bool = True) -> np.ndarray:
    """Load the cached RGB555-to-NTSC LUT (chroma-weighted CIELAB or Euclidean RGB)."""
    filename = "ntsc_lut_lab_v1.npy" if perceptual_lab else "ntsc_lut.npy"
    cache_path = Path(__file__).resolve().with_name(filename)
    try:
        lut = np.load(cache_path, allow_pickle=False)
        if lut.shape == (32, 32, 32) and lut.dtype == np.uint8:
            return lut
    except (EOFError, OSError, ValueError):
        pass

    levels = np.arange(32, dtype=np.uint16)
    grid = np.stack(np.meshgrid(levels, levels, levels, indexing="ij"), axis=-1)
    rgb555 = ((grid * 255 + 15) // 31).astype(np.uint8).reshape((-1, 3))
    lut_flat = np.empty(32 * 32 * 32, dtype=np.uint8)

    if perceptual_lab:
        palette_space = _srgb_to_lab(NTSC_PALETTE)
        query_space = _srgb_to_lab(rgb555)
        weights = np.array([0.72, 1.55, 1.55], dtype=np.float32)
        for offset in range(0, len(query_space), 1024):
            colors = query_space[offset : offset + 1024]
            delta = colors[:, None, :] - palette_space[None, :, :]
            distances = np.sum(delta * delta * weights[None, None, :], axis=2)
            lut_flat[offset : offset + len(colors)] = np.argmin(distances, axis=1)
    else:
        palette_i32 = NTSC_PALETTE.astype(np.int32)
        for offset in range(0, len(rgb555), 1024):
            colors = rgb555[offset : offset + 1024].astype(np.int32)
            delta = colors[:, None, :] - palette_i32[None, :, :]
            distances = np.sum(delta * delta, axis=2)
            lut_flat[offset : offset + len(colors)] = np.argmin(distances, axis=1)

    lut = lut_flat.reshape((32, 32, 32))
    temporary_path = cache_path.with_name(cache_path.name + ".tmp")
    with temporary_path.open("wb") as cache_file:
        np.save(cache_file, lut, allow_pickle=False)
    os.replace(temporary_path, cache_path)
    return lut


_GAMMA_CONTRAST_LUT = np.clip(
    ((np.arange(256, dtype=np.float32) / 255.0) ** (1.0 / 0.95) * 255.0 - 128.0) * 1.10 + 128.0,
    0,
    255,
).astype(np.float32)


def _apply_color_eq(rgb: np.ndarray, saturation: float = 1.32) -> np.ndarray:
    """Fast vectorized contrast/gamma/saturation grading for live toggling."""
    f = _GAMMA_CONTRAST_LUT[rgb]
    luma = (0.299 * f[:, :, 0] + 0.587 * f[:, :, 1] + 0.114 * f[:, :, 2])[:, :, None]
    f = luma + (f - luma) * saturation
    return np.clip(f, 0, 255).astype(np.uint8)


def convert_frame(
    rgb_frame: Union[bytes, np.ndarray],
    lut: np.ndarray,
    dither_strength: float,
    apply_eq: bool = False,
) -> np.ndarray:
    if isinstance(rgb_frame, np.ndarray):
        frame = rgb_frame
    else:
        frame = np.frombuffer(rgb_frame, dtype=np.uint8).reshape((HEIGHT, WIDTH, 3))
    if apply_eq:
        frame = _apply_color_eq(frame)
    if dither_strength > 0:
        frame = np.clip(
            frame.astype(np.float32) + (_DITHER_BASE * dither_strength)[:, :, None],
            0,
            255,
        ).astype(np.uint8)
    return lut[frame[:, :, 0] >> 3, frame[:, :, 1] >> 3, frame[:, :, 2] >> 3]


class LiveConfig:
    """Thread-safe runtime tuning & seek state driven via JSON lines on stdin."""

    def __init__(self, args: argparse.Namespace) -> None:
        self._lock = threading.Lock()
        self.dither_strength = 0.0 if args.no_dither else float(args.dither_strength)
        self.perceptual_lab = not bool(args.rgb_lut)
        self.no_eq = bool(args.no_eq)
        self.audio_enabled = not bool(args.no_audio)
        self.fps = float(args.fps)
        self.raw_audio = bool(args.raw_audio)
        self.loop = bool(args.loop)
        self._seek_sec: Optional[float] = None
        self._restart_media = False

    def snapshot(self) -> tuple[float, bool, bool, bool, float, bool, bool]:
        with self._lock:
            return (
                self.dither_strength,
                self.perceptual_lab,
                self.no_eq,
                self.audio_enabled,
                self.fps,
                self.raw_audio,
                self.loop,
            )

    def apply_tune(self, msg: dict) -> None:
        with self._lock:
            if "dither" in msg:
                self.dither_strength = max(0.0, min(1.0, float(msg["dither"])))
            if "lab" in msg:
                self.perceptual_lab = bool(msg["lab"])
            if "no_eq" in msg:
                self.no_eq = bool(msg["no_eq"])
            if "audio" in msg:
                self.audio_enabled = bool(msg["audio"])
            if "fps" in msg:
                self.fps = max(8.0, min(30.0, float(msg["fps"])))

    def request_seek(self, sec: float) -> None:
        with self._lock:
            self._seek_sec = max(0.0, float(sec))

    def request_restart_media(self, msg: dict) -> None:
        with self._lock:
            if "fps" in msg:
                self.fps = max(8.0, min(30.0, float(msg["fps"])))
            if "raw_audio" in msg:
                self.raw_audio = bool(msg["raw_audio"])
            if "loop" in msg:
                self.loop = bool(msg["loop"])
            if "audio" in msg:
                self.audio_enabled = bool(msg["audio"])
            if "sec" in msg:
                self._seek_sec = max(0.0, float(msg["sec"]))
            self._restart_media = True

    def pop_media_action(self) -> tuple[Optional[float], bool]:
        with self._lock:
            sec = self._seek_sec
            restart = self._restart_media
            self._seek_sec = None
            self._restart_media = False
            return sec, restart


def stdin_command_listener(live_cfg: LiveConfig, stop_event: threading.Event) -> None:
    """Read newline-delimited JSON tuning/seek commands from GUI stdin."""
    if sys.stdin is None or sys.stdin.isatty():
        return
    try:
        for raw_line in sys.stdin:
            if stop_event.is_set():
                break
            line = raw_line.strip()
            if not line:
                continue
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if not isinstance(msg, dict):
                continue
            cmd = msg.get("cmd")
            if cmd == "tune":
                live_cfg.apply_tune(msg)
            elif cmd == "seek" and "sec" in msg:
                live_cfg.request_seek(float(msg["sec"]))
            elif cmd == "restart_media":
                live_cfg.request_restart_media(msg)
    except (OSError, ValueError):
        pass


def encode_row_rle(row: Union[bytes, bytearray, np.ndarray]) -> bytes:
    """Vectorized NumPy byte-RLE encoder matching ESP decodeRleRowFromBuf()."""
    if isinstance(row, np.ndarray):
        arr = row
    else:
        arr = np.frombuffer(row, dtype=np.uint8)
    n = arr.size
    if n == 0:
        return b""

    changes = np.flatnonzero(arr[1:] != arr[:-1]) + 1
    starts = np.empty(changes.size + 1, dtype=np.int32)
    starts[0] = 0
    starts[1:] = changes
    ends = np.empty_like(starts)
    ends[:-1] = changes
    ends[-1] = n
    lengths = (ends - starts).tolist()
    starts_list = starts.tolist()
    values_list = arr[starts].tolist()
    raw = arr.tobytes()

    encoded = bytearray()
    lit_start = -1
    lit_len = 0

    for start, length, val in zip(starts_list, lengths, values_list):
        if length >= 3:
            if lit_len > 0:
                pos = lit_start
                rem = lit_len
                while rem > 0:
                    chunk = 128 if rem > 128 else rem
                    encoded.append(chunk - 1)
                    encoded.extend(raw[pos : pos + chunk])
                    pos += chunk
                    rem -= chunk
                lit_len = 0
            rem = length
            while rem > 0:
                chunk = 128 if rem == 130 else (129 if rem > 129 else rem)
                if chunk == 1:
                    encoded.append(0)
                else:
                    encoded.append(chunk + 126)
                encoded.append(val)
                rem -= chunk
        else:
            if lit_len == 0:
                lit_start = start
            lit_len += length

    if lit_len > 0:
        pos = lit_start
        rem = lit_len
        while rem > 0:
            chunk = 128 if rem > 128 else rem
            encoded.append(chunk - 1)
            encoded.extend(raw[pos : pos + chunk])
            pos += chunk
            rem -= chunk

    return bytes(encoded)


def encode_video_packet(
    pixels: np.ndarray,
    previous_pixels: Optional[np.ndarray],
    frame_id: int,
    keyframe: bool,
    single_buffer: bool = True,
) -> bytes:
    """Create one frame-end packet containing vectorized changed row records."""
    if keyframe or previous_pixels is None:
        dirty_rows = range(HEIGHT)
    else:
        dirty_rows = np.flatnonzero(np.any(pixels != previous_pixels, axis=1)).tolist()

    payload = bytearray()
    for row_y in dirty_rows:
        compressed = encode_row_rle(pixels[row_y])
        payload.extend((row_y, len(compressed) & 0xFF, len(compressed) >> 8))
        payload.extend(compressed)

    if len(payload) > 0xFFFF:
        raise ValueError("compressed video frame exceeds the TCP packet limit")

    flags = VIDEO_FLAG_FRAME_END | (VIDEO_FLAG_SINGLE_BUFFER if single_buffer else 0)
    return bytes(
        (
            VIDEO_PACKET_TYPE,
            frame_id & 0xFF,
            flags,
            len(payload) & 0xFF,
            (len(payload) >> 8) & 0xFF,
        )
    ) + payload


def build_control_packet(cmd: int, arg: int = 0) -> bytes:
    """Build a 4-byte TCP control packet (0x05, cmd, argLo, argHi)."""
    return bytes((CONTROL_PACKET_TYPE, cmd & 0xFF, arg & 0xFF, (arg >> 8) & 0xFF))


def discover_receivers(
    timeout: float = 1.5, port: int = TELEMETRY_UDP_PORT
) -> list[dict]:
    """Broadcast BE_DISCOVER on UDP :5002 and check mDNS basicengine.local."""
    found: dict[str, dict] = {}
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        sock.settimeout(0.25)
        targets = [("255.255.255.255", port), ("192.168.4.1", port)]
        try:
            infos = socket.getaddrinfo(DEFAULT_HOSTNAME, port, socket.AF_INET, socket.SOCK_DGRAM)
            for info in infos:
                targets.append((info[4][0], port))
        except OSError:
            pass

        for target in set(targets):
            try:
                sock.sendto(b"BE_DISCOVER", target)
            except OSError:
                pass

        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                data, addr = sock.recvfrom(512)
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                info = json.loads(data.decode("utf-8", errors="replace"))
            except ValueError:
                continue
            if isinstance(info, dict) and info.get("ip"):
                ip = str(info["ip"])
                found[ip] = info
            elif isinstance(info, dict):
                found[addr[0]] = {**info, "ip": addr[0]}
    finally:
        sock.close()
    return sorted(found.values(), key=lambda d: str(d.get("ip", "")))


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
    # Color EQ is applied live in NumPy (_apply_color_eq) so GUI presets toggle
    # immediately without restarting FFmpeg.
    _ = no_eq
    return (
        "scale=256:192:force_original_aspect_ratio=decrease:flags=lanczos,"
        "pad=256:192:(ow-iw)/2:(oh-ih)/2,setsar=1,"
        "unsharp=5:5:0.35:3:3:0.0"
    )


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


class FrameMailbox:
    """Thread-safe 1-slot latest-frame mailbox (drops stale live frames)."""

    def __init__(self) -> None:
        self._cond = threading.Condition()
        self._frame: Optional[np.ndarray] = None
        self._seq = 0
        self._closed = False

    def put(self, frame: np.ndarray) -> None:
        with self._cond:
            self._frame = frame
            self._seq += 1
            self._cond.notify()

    def get(self, last_seq: int, stop_event: threading.Event, timeout: float = 0.5) -> tuple[Optional[np.ndarray], int]:
        deadline = time.monotonic() + timeout
        with self._cond:
            while self._seq == last_seq and not self._closed and not stop_event.is_set():
                rem = deadline - time.monotonic()
                if rem <= 0:
                    return None, last_seq
                self._cond.wait(rem)
            if self._seq != last_seq and self._frame is not None:
                return self._frame, self._seq
            return None, last_seq

    def close(self) -> None:
        with self._cond:
            self._closed = True
            self._cond.notify_all()


def _letterbox_rgb_to_canvas(rgb: np.ndarray, no_eq: bool) -> np.ndarray:
    """Fast letterbox resize to 256x192 using OpenCV or Pillow."""
    src_h, src_w = rgb.shape[:2]
    scale = min(WIDTH / src_w, HEIGHT / src_h)
    dst_w = max(1, int(round(src_w * scale)))
    dst_h = max(1, int(round(src_h * scale)))
    off_x = (WIDTH - dst_w) // 2
    off_y = (HEIGHT - dst_h) // 2

    canvas = np.zeros((HEIGHT, WIDTH, 3), dtype=np.uint8)
    try:
        import cv2
        resized = cv2.resize(rgb, (dst_w, dst_h), interpolation=cv2.INTER_AREA)
    except ImportError:
        from PIL import Image
        resized = np.asarray(
            Image.fromarray(rgb).resize((dst_w, dst_h), Image.Resampling.BOX),
            dtype=np.uint8,
        )

    if not no_eq:
        f = resized.astype(np.float32)
        f = (f - 128.0) * 1.08 + 128.0
        luma = (0.299 * f[:, :, 0] + 0.587 * f[:, :, 1] + 0.114 * f[:, :, 2])[:, :, None]
        f = luma + (f - luma) * 1.22
        resized = np.clip(f, 0, 255).astype(np.uint8)

    canvas[off_y : off_y + dst_h, off_x : off_x + dst_w] = resized
    return canvas


def mss_capture_producer(
    live_cfg: LiveConfig,
    mailbox: FrameMailbox,
    stop_event: threading.Event,
    errors: queue.Queue,
) -> None:
    """Grab primary desktop via mss into the 1-slot FrameMailbox."""
    try:
        import mss
    except ImportError as error:
        errors.put(RuntimeError("mss is not installed: {}".format(error)))
        stop_event.set()
        mailbox.close()
        return

    next_tick = time.perf_counter()
    consecutive_errors = 0
    max_consecutive_errors = 15
    mss_cls = getattr(mss, "MSS", mss.mss)
    try:
        while not stop_event.is_set():
            try:
                with mss_cls() as sct:
                    monitor = sct.monitors[1] if len(sct.monitors) > 1 else sct.monitors[0]
                    while not stop_event.is_set():
                        _, _, _, _, fps, _, _ = live_cfg.snapshot()
                        period = 1.0 / max(8.0, fps)
                        shot = sct.grab(monitor)
                        consecutive_errors = 0
                        bgra = np.asarray(shot, dtype=np.uint8)
                        rgb = bgra[:, :, 2::-1]
                        # Color grading is applied live in convert_frame()
                        mailbox.put(_letterbox_rgb_to_canvas(rgb, no_eq=True))
                        next_tick += period
                        now = time.perf_counter()
                        if next_tick < now - period:
                            next_tick = now
                        wait_until(next_tick, stop_event)
            except Exception as error:
                if stop_event.is_set():
                    break
                consecutive_errors += 1
                if consecutive_errors >= max_consecutive_errors:
                    raise RuntimeError(
                        "mss desktop capture failed after {} retries: {}".format(
                            consecutive_errors, error
                        )
                    ) from error
                print(
                    "Warning: transient desktop capture error ({}/{}); retrying: {}".format(
                        consecutive_errors, max_consecutive_errors, error
                    ),
                    flush=True,
                )
                stop_event.wait(0.15)
                next_tick = time.perf_counter()
    except Exception as error:
        if not stop_event.is_set():
            errors.put(error)
            stop_event.set()
    finally:
        mailbox.close()


def ffmpeg_video_producer(
    process: subprocess.Popen,
    frame_queue: queue.Queue,
    stop_event: threading.Event,
    errors: queue.Queue,
) -> None:
    """Read raw RGB24 frames from FFmpeg into a bounded queue."""
    frame_bytes = WIDTH * HEIGHT * 3
    try:
        while not stop_event.is_set():
            raw = read_exact(process.stdout, frame_bytes)
            if raw is None:
                if process.wait() != 0:
                    raise ffmpeg_error(process, "Video")
                return
            frame = np.frombuffer(raw, dtype=np.uint8).reshape((HEIGHT, WIDTH, 3))
            while not stop_event.is_set():
                try:
                    frame_queue.put(frame, timeout=0.2)
                    break
                except queue.Full:
                    continue
    except Exception as error:
        if not stop_event.is_set():
            errors.put(error)
            stop_event.set()
    finally:
        try:
            frame_queue.put(None, timeout=0.2)
        except queue.Full:
            pass


def open_wasapi_loopback(
    device_name: str,
) -> tuple[object, object, int, int, int, queue.Queue]:
    """Open the selected Windows playback device with a non-blocking callback queue."""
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
        audio_q: queue.Queue = queue.Queue(maxsize=24)

        def _callback(in_data, _frame_count, _time_info, _status_flags):
            if in_data:
                try:
                    audio_q.put_nowait(in_data)
                except queue.Full:
                    try:
                        audio_q.get_nowait()
                    except queue.Empty:
                        pass
                    try:
                        audio_q.put_nowait(in_data)
                    except queue.Full:
                        pass
            return (None, pyaudio.paContinue)

        stream = audio.open(
            format=pyaudio.paInt16,
            channels=channels,
            rate=sample_rate,
            input=True,
            input_device_index=int(device["index"]),
            frames_per_buffer=frames_per_buffer,
            stream_callback=_callback,
        )
        return audio, stream, sample_rate, channels, frames_per_buffer, audio_q
    except Exception as error:
        audio.terminate()
        if isinstance(error, RuntimeError):
            raise
        raise RuntimeError("Could not open Windows audio loopback: {}".format(error)) from error


def audio_capture_feeder(
    process: subprocess.Popen,
    audio_q: queue.Queue,
    stop_event: threading.Event,
    errors: queue.Queue,
    fatal_on_error: bool = True,
) -> None:
    """Feed queued WASAPI callback samples into FFmpeg without blocking in PortAudio."""
    try:
        while not stop_event.is_set():
            try:
                samples = audio_q.get(timeout=0.1)
            except queue.Empty:
                continue
            if not samples:
                continue
            if process.stdin is None:
                raise RuntimeError("FFmpeg audio input pipe was not opened.")
            process.stdin.write(samples)
    except Exception as error:
        if not stop_event.is_set():
            if fatal_on_error:
                errors.put(
                    RuntimeError("Windows desktop audio capture stopped: {}".format(error))
                )
                stop_event.set()
            else:
                print(
                    "Warning: desktop audio stopped ({}); continuing video-only.".format(
                        error
                    ),
                    flush=True,
                )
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
    stream_epoch: float,
    stop_event: threading.Event,
    errors: queue.Queue,
    live_cfg: Optional[LiveConfig] = None,
    fatal_on_error: bool = True,
) -> None:
    sequence = 0
    pkt_index = 0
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
            send_audio = True
            if live_cfg is not None:
                _, _, _, send_audio, _, _, _ = live_cfg.snapshot()
            if send_audio:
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
            pkt_index += 1
            wait_until(stream_epoch + pkt_index * AUDIO_PACKET_SECONDS, stop_event)
    except Exception as error:
        if not stop_event.is_set():
            if fatal_on_error:
                errors.put(error)
                stop_event.set()
            else:
                print(
                    "Warning: desktop audio stopped ({}); continuing video-only.".format(
                        error
                    ),
                    flush=True,
                )


def send_tcp_packet(stream_socket: socket.socket, packet: bytes) -> None:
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
    if not 8 <= fps <= 30:
        raise argparse.ArgumentTypeError("FPS must be between 8 and 30")
    return fps


def parse_dither_strength(value: str) -> float:
    try:
        strength = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("dither strength must be a number") from error
    if not 0.0 <= strength <= 1.0:
        raise argparse.ArgumentTypeError("dither strength must be between 0.0 and 1.0")
    return strength


def parse_start_sec(value: str) -> float:
    try:
        start_sec = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("start time must be a number") from error
    if not math.isfinite(start_sec) or start_sec < 0:
        raise argparse.ArgumentTypeError(
            "start time must be a finite number greater than or equal to zero"
        )
    return start_sec


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ip", help="ESP8266 IPv4 address")
    parser.add_argument("--source", help="video file path or 'screen'")
    parser.add_argument(
        "--discover",
        action="store_true",
        help="discover BASIC Engine receivers on the LAN via UDP :5002 and exit",
    )
    parser.add_argument(
        "--start-sec",
        type=parse_start_sec,
        default=0.0,
        help="start playback at this input time in seconds (default: 0)",
    )
    parser.add_argument(
        "--fps", type=parse_fps, default=15.0, help="8-30 FPS (default: 15)"
    )
    parser.add_argument("--video-port", type=parse_port, default=5000, help="ESP TCP port (default: 5000)")
    parser.add_argument(
        "--telemetry-port",
        type=int,
        default=TELEMETRY_UDP_PORT,
        help="UDP port on host for ESP telemetry (0 disables; default: 5002)",
    )
    parser.add_argument(
        "--dither-strength",
        type=parse_dither_strength,
        default=None,
        help="4x4 Bayer dithering strength 0.0-1.0 (default: 0.0 for screen, 0.45 for video)",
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
    parser.add_argument(
        "--rgb-lut",
        action="store_true",
        help="use legacy Euclidean RGB LUT instead of perceptual CIELAB",
    )
    parser.add_argument(
        "--keyframe-interval",
        type=int,
        default=0,
        help="force full keyframe every N frames (0 = initial sync only; default: 0)",
    )
    parser.add_argument(
        "--legacy-protocol",
        action="store_true",
        help="send 1-frame delta with flags=0x01 for v1 receivers",
    )
    parser.add_argument(
        "--capture-backend",
        choices=("auto", "mss", "gdigrab"),
        default="auto",
        help="desktop capture backend for --source screen (default: auto)",
    )
    parser.add_argument("--hud", action="store_true", help="enable receiver TV HUD overlay")
    parser.add_argument("--spi-mhz", type=int, choices=(11, 14, 18), help="override VS23 SPI clock (MHz)")
    parser.add_argument("--pal", action="store_true", help="switch receiver to PAL mode")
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

    if args.discover:
        return args
    if not args.ip or not args.source:
        parser.error("--ip and --source are required unless --discover is used")
    try:
        ipaddress.IPv4Address(args.ip)
    except ipaddress.AddressValueError as error:
        parser.error("--ip must be a valid IPv4 address: {}".format(error))
    if args.telemetry_port < 0 or args.telemetry_port > 65535:
        parser.error("--telemetry-port must be between 0 and 65535")
    if args.dither_strength is None:
        args.dither_strength = 0.0 if args.source == "screen" else 0.45
    if args.keyframe_interval < 0:
        parser.error("--keyframe-interval must be >= 0")
    return args


def _has_mss() -> bool:
    try:
        import mss  # noqa: F401
        return True
    except ImportError:
        return False


def run(args: argparse.Namespace) -> None:
    if args.discover:
        receivers = discover_receivers()
        print(json.dumps(receivers, indent=2))
        return

    if args.source != "screen" and not Path(args.source).is_file():
        raise FileNotFoundError("source video does not exist: {}".format(args.source))

    use_mss = (
        args.source == "screen"
        and args.capture_backend in ("auto", "mss")
        and _has_mss()
    )
    if args.source == "screen" and args.capture_backend == "mss" and not use_mss:
        raise RuntimeError("Requested --capture-backend mss, but 'mss' is not installed.")

    need_ffmpeg = (not use_mss) or (not args.no_audio)
    if need_ffmpeg:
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
                print("Warning: source has no audio stream; continuing without audio.")
                args.no_audio = True
            else:
                raise RuntimeError("Could not inspect source audio: {}".format(probe_error.strip()))

    live_cfg = LiveConfig(args)
    luts: dict[bool, Optional[np.ndarray]] = {
        True: load_or_create_lut(perceptual_lab=True) if not args.rgb_lut else None,
        False: load_or_create_lut(perceptual_lab=False) if args.rgb_lut else None,
    }
    video_process = None
    audio_process = None
    audio_thread = None
    audio_capture_thread = None
    video_thread = None
    audio_capture = None
    stop_event = threading.Event()
    media_stop = threading.Event()
    errors: queue.Queue = queue.Queue()
    stats = StreamStats()
    timer_library = enable_windows_timer_resolution()
    destination_ip = str(ipaddress.IPv4Address(args.ip))
    stream_socket = None
    audio_socket = None
    stdin_thread = threading.Thread(
        target=stdin_command_listener,
        args=(live_cfg, stop_event),
        name="stdin-cmd-listener",
        daemon=True,
    )
    stdin_thread.start()

    def stop_media() -> None:
        nonlocal video_process, audio_process, video_thread, audio_thread
        nonlocal audio_capture_thread, audio_capture
        media_stop.set()
        for proc in (audio_process, video_process):
            if proc is not None and proc.poll() is None:
                proc.terminate()
        # Join worker threads FIRST before tearing down PortAudio C memory!
        for t in (video_thread, audio_thread, audio_capture_thread):
            if t is not None:
                t.join(timeout=1.5)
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
            audio_capture = None
        for proc in (audio_process, video_process):
            if proc is not None:
                for pipe in (proc.stdout, proc.stderr):
                    if pipe is not None:
                        try:
                            pipe.close()
                        except OSError:
                            pass
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
        video_process = None
        audio_process = None
        video_thread = None
        audio_thread = None
        audio_capture_thread = None

    def start_media(frame_q: Optional[queue.Queue], mb: Optional[FrameMailbox]) -> float:
        nonlocal video_process, audio_process, video_thread, audio_thread
        nonlocal audio_capture_thread, audio_capture
        media_stop.clear()
        _, _, _, _, cur_fps, cur_raw_audio, cur_loop = live_cfg.snapshot()
        args.fps = cur_fps
        args.raw_audio = cur_raw_audio
        args.loop = cur_loop

        if use_mss and mb is not None:
            video_thread = threading.Thread(
                target=mss_capture_producer,
                args=(live_cfg, mb, media_stop, errors),
                name="mss-video-capture",
                daemon=True,
            )
            video_thread.start()
        else:
            assert frame_q is not None
            video_process = subprocess.Popen(
                video_command(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE
            )
            video_thread = threading.Thread(
                target=ffmpeg_video_producer,
                args=(video_process, frame_q, media_stop, errors),
                name="ffmpeg-video-reader",
                daemon=True,
            )
            video_thread.start()

        epoch = time.perf_counter()
        if not args.no_audio and audio_socket is not None:
            capture_format = None
            if args.source == "screen":
                try:
                    audio_capture = open_wasapi_loopback(args.audio_device)
                    capture_format = (audio_capture[2], audio_capture[3])
                except (RuntimeError, ValueError) as audio_err:
                    print(
                        "Warning: desktop audio unavailable ({}); continuing video-only.".format(
                            audio_err
                        ),
                        flush=True,
                    )
                    audio_capture = None
            if args.source != "screen" or audio_capture is not None:
                audio_process = subprocess.Popen(
                    audio_command(args, capture_format),
                    stdin=subprocess.PIPE if audio_capture is not None else None,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                )
                fatal_audio = args.source != "screen"
                if audio_capture is not None:
                    audio_capture_thread = threading.Thread(
                        target=audio_capture_feeder,
                        args=(
                            audio_process,
                            audio_capture[5],
                            media_stop,
                            errors,
                            fatal_audio,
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
                        epoch,
                        media_stop,
                        errors,
                        live_cfg,
                        fatal_audio,
                    ),
                    name="audio-sender",
                    daemon=True,
                )
                audio_thread.start()
        return epoch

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
        stream_socket.settimeout(12.0)
        stream_socket.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
        stream_socket.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 24576)
        stream_socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

        if not args.legacy_protocol:
            if args.telemetry_port > 0:
                send_tcp_packet(stream_socket, build_control_packet(CTRL_TELEM_PORT, args.telemetry_port))
            if args.hud:
                send_tcp_packet(stream_socket, build_control_packet(CTRL_HUD, 1))
            if args.spi_mhz is not None:
                send_tcp_packet(stream_socket, build_control_packet(CTRL_SPI_MHZ, args.spi_mhz))
            if args.pal:
                send_tcp_packet(stream_socket, build_control_packet(CTRL_PAL_MODE, 1))

        if not args.no_audio:
            audio_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            audio_socket.connect((destination_ip, AUDIO_UDP_PORT))

        mailbox: Optional[FrameMailbox] = FrameMailbox() if use_mss else None
        frame_queue: Optional[queue.Queue] = None if use_mss else queue.Queue(maxsize=2)
        print(
            "Capture backend: {}".format("mss (1-slot mailbox)" if use_mss else "ffmpeg"),
            flush=True,
        )

        stats.start()
        stream_epoch = start_media(frame_queue, mailbox)

        single_buffer = not args.legacy_protocol
        prev_buffers: list[Optional[np.ndarray]] = [None, None]
        frame_id = 0
        frame_number = 0
        last_mailbox_seq = 0
        last_send_time = time.monotonic()

        while not stop_event.is_set():
            if not errors.empty():
                raise errors.get()

            seek_sec, restart_req = live_cfg.pop_media_action()
            if (seek_sec is not None or restart_req) and not use_mss:
                if seek_sec is not None:
                    args.start_sec = seek_sec
                    print("Seek -> {:.2f}s".format(seek_sec), flush=True)
                else:
                    print("Applying media settings live...", flush=True)
                stop_media()
                while not errors.empty():
                    errors.get_nowait()
                frame_queue = queue.Queue(maxsize=2)
                prev_buffers = [None, None]
                frame_number = 0
                stream_epoch = start_media(frame_queue, None)
                continue

            if mailbox is not None:
                rgb_frame, last_mailbox_seq = mailbox.get(last_mailbox_seq, stop_event, timeout=0.25)
                if rgb_frame is None:
                    continue
            else:
                assert frame_queue is not None
                try:
                    rgb_frame = frame_queue.get(timeout=0.1)
                except queue.Empty:
                    continue
                if rgb_frame is None:
                    break

            dither_strength, use_lab, no_eq, _, cur_fps, _, _ = live_cfg.snapshot()
            lut = luts.get(use_lab)
            if lut is None:
                lut = load_or_create_lut(perceptual_lab=use_lab)
                luts[use_lab] = lut

            pixels = convert_frame(rgb_frame, lut, dither_strength, apply_eq=not no_eq)
            slot = (frame_number & 1) if single_buffer else 0
            prev_buf = prev_buffers[slot]
            other_buf = prev_buffers[1 - slot] if single_buffer else prev_buf
            periodic_kf = (
                args.keyframe_interval > 0
                and frame_number % args.keyframe_interval == 0
            )
            keyframe = (prev_buf is None) or periodic_kf

            if (
                use_mss
                and not keyframe
                and single_buffer
                and prev_buf is not None
                and other_buf is not None
                and np.array_equal(pixels, prev_buf)
                and np.array_equal(pixels, other_buf)
                and (time.monotonic() - last_send_time) < 1.0
            ):
                stats.report_if_due()
                continue

            packet = encode_video_packet(
                pixels, prev_buf, frame_id, keyframe, single_buffer=single_buffer
            )

            if not stop_event.is_set():
                send_tcp_packet(stream_socket, packet)
                last_send_time = time.monotonic()
                stats.video_packet(len(packet), pixels.size)
                prev_buffers[slot] = pixels.copy()
                stats.video_frame()
                frame_id = (frame_id + 1) & 0xFF
                frame_number += 1

            stats.report_if_due()
            if not use_mss:
                wait_until(stream_epoch + frame_number / max(8.0, cur_fps), stop_event)

        if not errors.empty():
            raise errors.get()
        stop_event.set()
        stats.report_if_due(force=True)
    finally:
        stop_event.set()
        stop_media()
        if stream_socket is not None:
            try:
                stream_socket.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            stream_socket.close()
        if audio_socket is not None:
            audio_socket.close()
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
