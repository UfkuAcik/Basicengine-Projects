#!/usr/bin/env python3
"""Studio-dark desktop interface v1.0 for the BASIC Engine Wi-Fi TV streamer."""

from __future__ import annotations

from collections import deque
import csv
import json
import os
import queue
import re
import socket
import subprocess
import sys
import threading
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

import customtkinter as ctk

APP_DIR = Path(__file__).resolve().parent
if str(APP_DIR) not in sys.path:
    sys.path.insert(0, str(APP_DIR))

from streamer import (  # noqa: E402
    TELEMETRY_UDP_PORT,
    discover_receivers,
)

DEFAULT_FPS = 15
PRESETS = {
    "Text & UI": (
        0.0,
        True,
        "No dithering or color boost. Crisp rendering for text and desktop UIs.",
    ),
    "Balanced": (
        0.45,
        False,
        "Palette-matched Bayer dithering with rich NTSC color balance.",
    ),
    "Vivid Cinema": (
        0.65,
        False,
        "Stronger optical color mixing and vivid contrast for movies & nature video.",
    ),
    "Color Gradients": (
        0.85,
        False,
        "Maximum Bayer dithering for smooth skies and tonal gradients.",
    ),
}
STATS_PATTERN = re.compile(
    r"FPS=([0-9.]+).*?total_KB/s=([0-9.]+)"
    r"(?:.*?video_ratio=([0-9.]+%))?"
    r"(?:.*?audio=([0-9.]+)\s*pkt/s)?"
)
SPARK_MAX_POINTS = 60
MAX_TELEMETRY_ROWS = 10000

# Studio dark palette
BG_CANVAS = "#0B0F17"
BG_CARD = "#121824"
BG_CARD_ALT = "#161E2E"
BG_INPUT = "#0D121B"
BORDER_SUBTLE = "#1F293B"
BORDER_STRONG = "#2D3A52"
TEXT_PRIMARY = "#F1F5F9"
TEXT_SECONDARY = "#94A3B8"
TEXT_MUTED = "#64748B"
ACCENT_BLUE = "#3B82F6"
ACCENT_BLUE_HOVER = "#2563EB"
ACCENT_GREEN = "#10B981"
ACCENT_GREEN_HOVER = "#059669"
ACCENT_AMBER = "#F59E0B"
ACCENT_PURPLE = "#A855F7"
ACCENT_RED = "#EF4444"
ACCENT_RED_HOVER = "#DC2626"

CONNECTION_STYLES = {
    "Disconnected": ("#1E293B", "#94A3B8", "●"),
    "Connecting...": ("#451A03", "#FCD34D", "●"),
    "Connected": ("#052E16", "#6EE7B7", "●"),
    "Connection Failed": ("#450A0A", "#FCA5A5", "●"),
}


def format_time(seconds: float) -> str:
    total_seconds = max(0, int(seconds))
    return "{:02d}:{:02d}".format(total_seconds // 60, total_seconds % 60)


class SparklineChart(ctk.CTkFrame):
    """Compact dark Canvas sparkline for live receiver telemetry."""

    def __init__(self, master, title: str, color: str, unit: str = "") -> None:
        super().__init__(
            master,
            fg_color=BG_INPUT,
            corner_radius=9,
            border_width=1,
            border_color=BORDER_SUBTLE,
            height=74,
        )
        self.grid_propagate(False)
        self.grid_columnconfigure(0, weight=1)
        self.grid_rowconfigure(1, weight=1)

        self._color = color
        self._unit = unit
        self._values: deque[float] = deque(maxlen=SPARK_MAX_POINTS)

        top = ctk.CTkFrame(self, fg_color="transparent")
        top.grid(row=0, column=0, sticky="ew", padx=10, pady=(6, 0))
        top.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            top,
            text=title,
            text_color=TEXT_MUTED,
            font=ctk.CTkFont(family="Segoe UI" if os.name == "nt" else "Inter", size=9, weight="bold"),
        ).grid(row=0, column=0, sticky="w")
        self._val_lbl = ctk.CTkLabel(
            top,
            text="--",
            text_color=TEXT_PRIMARY,
            font=ctk.CTkFont(family="Consolas" if os.name == "nt" else "Monospace", size=11, weight="bold"),
        )
        self._val_lbl.grid(row=0, column=1, sticky="e")

        self._canvas = tk.Canvas(
            self,
            bg=BG_INPUT,
            highlightthickness=0,
            bd=0,
            height=38,
        )
        self._canvas.grid(row=1, column=0, sticky="nsew", padx=8, pady=(2, 6))
        self._canvas.bind("<Configure>", lambda _e: self._redraw())

    def push(self, value: float, display: str | None = None) -> None:
        self._values.append(float(value))
        self._val_lbl.configure(
            text=display if display is not None else "{:.1f}{}".format(value, self._unit)
        )
        self._redraw()

    def clear(self) -> None:
        self._values.clear()
        self._val_lbl.configure(text="--")
        self._redraw()

    def _redraw(self) -> None:
        c = self._canvas
        w = c.winfo_width()
        h = c.winfo_height()
        if w < 4 or h < 4:
            return
        c.delete("all")
        if len(self._values) < 2:
            c.create_line(0, h - 2, w, h - 2, fill="#1E293B", width=1)
            return
        vals = list(self._values)
        vmin = min(vals)
        vmax = max(vals)
        span = (vmax - vmin) if (vmax - vmin) > 1e-6 else max(1.0, vmax)
        base = vmin if vmin < 0 else 0.0
        top = vmax if vmax > base else base + 1.0
        if top - base < span * 0.2:
            top = base + span
        pad_y = 3
        usable_h = max(2, h - pad_y * 2)
        n = len(vals)
        pts: list[float] = []
        for idx, v in enumerate(vals):
            x = (idx / (SPARK_MAX_POINTS - 1)) * w
            if n < SPARK_MAX_POINTS:
                x = (idx / max(1, n - 1)) * w
            norm = max(0.0, min(1.0, (v - base) / (top - base)))
            y = pad_y + (1.0 - norm) * usable_h
            pts.extend((x, y))
        c.create_line(0, h - 1, w, h - 1, fill="#1E293B", width=1)
        c.create_line(*pts, fill=self._color, width=2, smooth=False)


class StreamerApp(ctk.CTk):
    def __init__(self) -> None:
        super().__init__()
        ctk.set_appearance_mode("dark")
        ctk.set_default_color_theme("dark-blue")

        self.title("BASIC Engine Wi-Fi TV Streamer v1.0")
        self.geometry("1160x880")
        self.minsize(1000, 790)
        self.configure(fg_color=BG_CANVAS)

        self.ui_font = "Segoe UI" if os.name == "nt" else "Inter"
        self.mono_font = "Consolas" if os.name == "nt" else "Monospace"

        self.ip = tk.StringVar(value=self._load_saved_ip())
        self.source_mode = tk.StringVar(value="Video File")
        self.source_path = tk.StringVar()
        self.preset = tk.StringVar(value="Balanced")
        self._last_video_preset = "Balanced"
        self.fps = tk.DoubleVar(value=float(DEFAULT_FPS))
        self.dither = tk.DoubleVar(value=0.45)
        self.use_lab_lut = tk.BooleanVar(value=True)
        self.no_eq = False
        self.loop = tk.BooleanVar(value=False)
        self.audio = tk.BooleanVar(value=True)
        self.audio_filter = tk.BooleanVar(value=True)
        self.hud_enabled = tk.BooleanVar(value=False)
        self.spi_mhz = tk.StringVar(value="14 MHz")
        self.pattern_mode = tk.StringVar(value="Ready")

        self.seek_position = tk.DoubleVar(value=0)
        self.status = tk.StringVar(value="●  Idle")
        self.connection_status = tk.StringVar(value="●  Disconnected")
        self.time_label = tk.StringVar(value="00:00 / 00:00")
        self.fps_label = tk.StringVar(value="--")
        self.bandwidth_label = tk.StringVar(value="--")
        self.ratio_label = tk.StringVar(value="--")
        self.audio_rate_label = tk.StringVar(value="--")
        self.esp_rssi_label = tk.StringVar(value="--")
        self.esp_heap_label = tk.StringVar(value="--")
        self.esp_spi_label = tk.StringVar(value="--")
        self.esp_drop_label = tk.StringVar(value="--")
        self.source_hint = tk.StringVar(
            value="Select an MP4, MKV, AVI, MOV, or WebM file to stream via FFmpeg."
        )

        self.duration = 0.0
        self.stream_started_at = 0.0
        self.stream_start_position = 0.0
        self.seeking = False
        self._seek_after_id: str | None = None
        self._fps_after_id: str | None = None
        self.process: subprocess.Popen | None = None
        self.pending_restart = False
        self.messages: queue.Queue[tuple[str, object]] = queue.Queue()
        self.connected_ip: str | None = None
        self.connection_request = 0

        self.telemetry_history: deque[dict] = deque(maxlen=MAX_TELEMETRY_ROWS)
        self._telem_stop = threading.Event()
        self._telem_sock: socket.socket | None = None
        self._telem_port = 0
        self._start_telemetry_listener()

        self._build_layout()
        self.ip.trace_add("write", self._ip_changed)
        if hasattr(self, "_startup_error"):
            self._append_log(self._startup_error)
        self._update_start_button()
        self._set_source_controls()
        self.after(100, self._poll_messages)
        self.protocol("WM_DELETE_WINDOW", self._close)

    def _start_telemetry_listener(self) -> None:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.bind(("0.0.0.0", TELEMETRY_UDP_PORT))
        except OSError:
            sock.bind(("0.0.0.0", 0))
        sock.settimeout(0.4)
        self._telem_sock = sock
        self._telem_port = sock.getsockname()[1]

        def reader() -> None:
            while not self._telem_stop.is_set():
                try:
                    data, addr = sock.recvfrom(1024)
                except socket.timeout:
                    continue
                except OSError:
                    break
                try:
                    payload = json.loads(data.decode("utf-8", errors="replace"))
                except ValueError:
                    continue
                if isinstance(payload, dict):
                    self.messages.put(("esp_udp", (addr[0], payload)))

        threading.Thread(target=reader, name="esp-telemetry-udp", daemon=True).start()

    def _load_saved_ip(self) -> str:
        state_path = APP_DIR / ".gui_state.json"
        try:
            with state_path.open("r", encoding="utf-8") as state_file:
                state = json.load(state_file)
        except FileNotFoundError:
            return "192.168.4.1"
        except (OSError, ValueError) as error:
            self._startup_error = "Could not load saved ESP IP: {}".format(error)
            return "192.168.4.1"
        saved_ip = state.get("ip") if isinstance(state, dict) else None
        return saved_ip if isinstance(saved_ip, str) and saved_ip else "192.168.4.1"

    def _save_ip(self, ip: str) -> None:
        state_path = APP_DIR / ".gui_state.json"
        try:
            with state_path.open("w", encoding="utf-8") as state_file:
                json.dump({"ip": ip}, state_file, indent=2)
                state_file.write("\n")
        except OSError as error:
            self._append_log("Could not save ESP IP to {}: {}".format(state_path, error))

    def _build_layout(self) -> None:
        self.grid_columnconfigure(0, weight=1)
        self.grid_rowconfigure(5, weight=1)

        # Header
        header = ctk.CTkFrame(self, fg_color="transparent")
        header.grid(row=0, column=0, sticky="ew", padx=24, pady=(14, 8))
        header.grid_columnconfigure(0, weight=1)

        title_stack = ctk.CTkFrame(header, fg_color="transparent")
        title_stack.grid(row=0, column=0, sticky="w")
        ctk.CTkLabel(
            title_stack,
            text="BASIC Engine Wi-Fi TV Streamer",
            font=ctk.CTkFont(family=self.ui_font, size=23, weight="bold"),
            text_color=TEXT_PRIMARY,
        ).pack(anchor="w")

        meta_row = ctk.CTkFrame(title_stack, fg_color="transparent")
        meta_row.pack(anchor="w", pady=(4, 0))
        for text in ("256×192 NTSC/PAL", "2-Frame Delta+RLE · TCP :5000", "I2S :5001 · Telem :5002"):
            ctk.CTkLabel(
                meta_row,
                text=text,
                height=22,
                corner_radius=6,
                fg_color="#172033",
                text_color="#93C5FD",
                font=ctk.CTkFont(family=self.mono_font, size=10, weight="bold"),
                padx=9,
            ).pack(side="left", padx=(0, 6))

        self.status_badge = ctk.CTkLabel(
            header,
            textvariable=self.status,
            width=126,
            height=34,
            corner_radius=17,
            fg_color="#1E293B",
            text_color="#CBD5E1",
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.status_badge.grid(row=0, column=1, sticky="e")

        ctk.CTkFrame(self, height=1, fg_color=BORDER_SUBTLE).grid(
            row=1, column=0, sticky="ew", padx=24, pady=(0, 10)
        )

        # 2-column Bento Grid
        workspace = ctk.CTkFrame(self, fg_color="transparent")
        workspace.grid(row=2, column=0, sticky="ew", padx=24, pady=(0, 10))
        workspace.grid_columnconfigure(0, weight=3, uniform="cols")
        workspace.grid_columnconfigure(1, weight=2, uniform="cols")
        workspace.grid_rowconfigure(0, weight=1)

        left_col = ctk.CTkFrame(workspace, fg_color="transparent")
        left_col.grid(row=0, column=0, sticky="nsew", padx=(0, 8))
        left_col.grid_columnconfigure(0, weight=1)
        left_col.grid_rowconfigure(1, weight=1)

        self._build_connection_card(left_col)
        self._build_media_card(left_col)
        self._build_settings_card(workspace)

        # Transport & Metrics Strip
        controls = ctk.CTkFrame(
            self,
            fg_color=BG_CARD,
            corner_radius=12,
            border_width=1,
            border_color=BORDER_SUBTLE,
        )
        controls.grid(row=3, column=0, sticky="ew", padx=24, pady=(0, 8))
        controls.grid_columnconfigure(0, weight=1)

        buttons = ctk.CTkFrame(controls, fg_color="transparent")
        buttons.grid(row=0, column=0, sticky="w", padx=14, pady=9)
        self.start_button = ctk.CTkButton(
            buttons,
            text="▶  Start Stream",
            command=self.start_stream,
            width=144,
            height=40,
            corner_radius=10,
            fg_color="#143A2C",
            hover_color=ACCENT_GREEN_HOVER,
            border_width=1,
            border_color="#1E5C45",
            text_color="#052E16",
            text_color_disabled="#6EE7B7",
            font=ctk.CTkFont(family=self.ui_font, size=13, weight="bold"),
        )
        self.start_button.grid(row=0, column=0, padx=(0, 8))
        self.stop_button = ctk.CTkButton(
            buttons,
            text="■  Stop",
            command=self.stop_stream,
            width=92,
            height=40,
            corner_radius=10,
            fg_color="#3B1D24",
            hover_color=ACCENT_RED_HOVER,
            border_width=1,
            border_color="#5C2833",
            text_color="#FFFFFF",
            text_color_disabled="#94A3B8",
            state="disabled",
            font=ctk.CTkFont(family=self.ui_font, size=13, weight="bold"),
        )
        self.stop_button.grid(row=0, column=1)

        metrics = ctk.CTkFrame(controls, fg_color="transparent")
        metrics.grid(row=0, column=1, sticky="e", padx=14, pady=8)
        self._metric_tile(metrics, 0, "PC FPS", self.fps_label, 88)
        self._metric_tile(metrics, 1, "KB/S", self.bandwidth_label, 88)
        self._metric_tile(metrics, 2, "RATIO", self.ratio_label, 84)
        self._metric_tile(metrics, 3, "AUD PKT/S", self.audio_rate_label, 88)
        self._metric_tile(metrics, 4, "ESP RSSI", self.esp_rssi_label, 88)
        self._metric_tile(metrics, 5, "ESP HEAP", self.esp_heap_label, 88)
        self._metric_tile(metrics, 6, "SPI µS", self.esp_spi_label, 84)
        self._metric_tile(metrics, 7, "AUD DROP", self.esp_drop_label, 84)

        # Live Telemetry Sparklines Row
        spark_card = ctk.CTkFrame(
            self,
            fg_color=BG_CARD,
            corner_radius=12,
            border_width=1,
            border_color=BORDER_SUBTLE,
        )
        spark_card.grid(row=4, column=0, sticky="ew", padx=24, pady=(0, 8))
        for col in range(4):
            spark_card.grid_columnconfigure(col, weight=1, uniform="sparks")

        self.spark_fps = SparklineChart(spark_card, "ESP FPS", ACCENT_GREEN, " FPS")
        self.spark_fps.grid(row=0, column=0, sticky="ew", padx=(12, 5), pady=9)
        self.spark_kbps = SparklineChart(spark_card, "BANDWIDTH", ACCENT_BLUE, " KB/s")
        self.spark_kbps.grid(row=0, column=1, sticky="ew", padx=5, pady=9)
        self.spark_spi = SparklineChart(spark_card, "ESP SPI LATENCY", ACCENT_AMBER, " µs")
        self.spark_spi.grid(row=0, column=2, sticky="ew", padx=5, pady=9)
        self.spark_heap = SparklineChart(spark_card, "ESP FREE HEAP", ACCENT_PURPLE, " KB")
        self.spark_heap.grid(row=0, column=3, sticky="ew", padx=(5, 12), pady=9)

        # Console / Telemetry Log Card
        log_card = ctk.CTkFrame(
            self,
            fg_color=BG_CARD,
            corner_radius=12,
            border_width=1,
            border_color=BORDER_SUBTLE,
        )
        log_card.grid(row=5, column=0, sticky="nsew", padx=24, pady=(0, 14))
        log_card.grid_rowconfigure(1, weight=1)
        log_card.grid_columnconfigure(0, weight=1)

        log_header = ctk.CTkFrame(log_card, fg_color="transparent")
        log_header.grid(row=0, column=0, sticky="ew", padx=16, pady=(9, 4))
        log_header.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            log_header,
            text="STREAM TELEMETRY & LOG",
            font=ctk.CTkFont(family=self.ui_font, size=11, weight="bold"),
            text_color=TEXT_SECONDARY,
        ).grid(row=0, column=0, sticky="w")

        log_actions = ctk.CTkFrame(log_header, fg_color="transparent")
        log_actions.grid(row=0, column=1, sticky="e")
        for label, cmd in (
            ("Export CSV", self._export_csv),
            ("Export JSON", self._export_json),
            ("Copy", self._copy_log),
            ("Clear", self._clear_log),
        ):
            ctk.CTkButton(
                log_actions,
                text=label,
                command=cmd,
                width=78 if "Export" in label else 58,
                height=26,
                corner_radius=6,
                fg_color="#1E293B",
                hover_color="#2D3A52",
                text_color="#CBD5E1",
                font=ctk.CTkFont(family=self.ui_font, size=11),
            ).pack(side="left", padx=(6, 0))

        self.log = ctk.CTkTextbox(
            log_card,
            fg_color=BG_INPUT,
            text_color="#CBD5E1",
            border_width=1,
            border_color=BORDER_SUBTLE,
            corner_radius=8,
            height=96,
            font=ctk.CTkFont(family=self.mono_font, size=12),
            wrap="word",
        )
        self.log.grid(row=1, column=0, sticky="nsew", padx=14, pady=(2, 12))
        self._append_log(
            "Ready (UDP telemetry bound to :{}). Click Discover or Connect to pair with ESP-12F.".format(
                self._telem_port
            )
        )

    def _card(self, parent: ctk.CTkFrame, step: str, title: str) -> ctk.CTkFrame:
        card = ctk.CTkFrame(
            parent,
            fg_color=BG_CARD,
            corner_radius=12,
            border_width=1,
            border_color=BORDER_SUBTLE,
        )
        card.grid_rowconfigure(1, weight=1)
        card.grid_columnconfigure(0, weight=1)

        head = ctk.CTkFrame(card, fg_color="transparent")
        head.grid(row=0, column=0, sticky="ew", padx=18, pady=(11, 6))
        ctk.CTkLabel(
            head,
            text=step,
            width=26,
            height=22,
            corner_radius=6,
            fg_color="#1D2B44",
            text_color="#60A5FA",
            font=ctk.CTkFont(family=self.mono_font, size=10, weight="bold"),
        ).pack(side="left", padx=(0, 8))
        ctk.CTkLabel(
            head,
            text=title,
            font=ctk.CTkFont(family=self.ui_font, size=15, weight="bold"),
            text_color=TEXT_PRIMARY,
        ).pack(side="left")
        return card

    def _build_connection_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "01", "Receiver Connection & Controls")
        card.grid(row=0, column=0, sticky="ew", pady=(0, 10))

        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="ew", padx=18, pady=(0, 12))
        body.grid_columnconfigure(0, weight=1)

        ctk.CTkLabel(
            body,
            text="ESP-12F IP ADDRESS (OR BASICENGINE.LOCAL)",
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
            text_color=TEXT_SECONDARY,
        ).grid(row=0, column=0, sticky="w", pady=(0, 5))

        ip_row = ctk.CTkFrame(body, fg_color="transparent")
        ip_row.grid(row=1, column=0, sticky="ew")
        ip_row.grid_columnconfigure(0, weight=1)
        self.ip_entry = ctk.CTkEntry(
            ip_row,
            textvariable=self.ip,
            height=36,
            corner_radius=8,
            placeholder_text="192.168.4.1",
            border_color=BORDER_STRONG,
            fg_color=BG_INPUT,
            font=ctk.CTkFont(family=self.mono_font, size=13),
        )
        self.ip_entry.grid(row=0, column=0, sticky="ew", padx=(0, 8))
        self.ip_entry.bind("<Return>", lambda _e: self.connect())

        self.discover_button = ctk.CTkButton(
            ip_row,
            text="Discover",
            command=self._discover,
            width=86,
            height=36,
            corner_radius=8,
            fg_color="#1E293B",
            hover_color="#2D3A52",
            text_color=TEXT_PRIMARY,
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.discover_button.grid(row=0, column=1, padx=(0, 8))

        self.connect_button = ctk.CTkButton(
            ip_row,
            text="Connect",
            command=self.connect,
            width=92,
            height=36,
            corner_radius=8,
            fg_color=ACCENT_BLUE,
            hover_color=ACCENT_BLUE_HOVER,
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.connect_button.grid(row=0, column=2, padx=(0, 8))

        ctk.CTkButton(
            ip_row,
            text="Web UI",
            command=self._open_web_ui,
            width=72,
            height=36,
            corner_radius=8,
            fg_color="#172033",
            hover_color="#253249",
            text_color="#93C5FD",
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        ).grid(row=0, column=3)

        status_row = ctk.CTkFrame(body, fg_color="transparent")
        status_row.grid(row=2, column=0, sticky="ew", pady=(10, 0))
        status_row.grid_columnconfigure(1, weight=1)

        bg, fg, _ = CONNECTION_STYLES["Disconnected"]
        self.connection_badge = ctk.CTkLabel(
            status_row,
            textvariable=self.connection_status,
            height=26,
            corner_radius=13,
            fg_color=bg,
            text_color=fg,
            padx=12,
            font=ctk.CTkFont(family=self.ui_font, size=11, weight="bold"),
        )
        self.connection_badge.grid(row=0, column=0, sticky="w")

        # Receiver quick controls strip
        ctrl_row = ctk.CTkFrame(status_row, fg_color="transparent")
        ctrl_row.grid(row=0, column=1, sticky="e")
        ctk.CTkSwitch(
            ctrl_row,
            text="TV HUD",
            variable=self.hud_enabled,
            command=self._send_hud_toggle,
            width=78,
            fg_color="#283548",
            progress_color=ACCENT_BLUE,
            font=ctk.CTkFont(family=self.ui_font, size=11),
            text_color=TEXT_PRIMARY,
        ).pack(side="left", padx=(0, 10))
        ctk.CTkOptionMenu(
            ctrl_row,
            values=["11 MHz", "14 MHz", "18 MHz"],
            variable=self.spi_mhz,
            command=self._send_spi_change,
            width=86,
            height=26,
            corner_radius=6,
            fg_color=BG_INPUT,
            button_color="#1E293B",
            button_hover_color="#2D3A52",
            font=ctk.CTkFont(family=self.mono_font, size=10, weight="bold"),
        ).pack(side="left", padx=(0, 10))
        ctk.CTkSegmentedButton(
            ctrl_row,
            values=["Ready", "Bars", "Grid"],
            variable=self.pattern_mode,
            command=self._send_pattern,
            height=26,
            corner_radius=6,
            fg_color=BG_INPUT,
            selected_color="#1D4ED8",
            unselected_color=BG_INPUT,
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
        ).pack(side="left")

    def _build_media_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "02", "Media Source & Playback")
        card.grid(row=1, column=0, sticky="nsew")

        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="nsew", padx=18, pady=(0, 14))
        body.grid_columnconfigure(0, weight=1)

        self.source_segmented = ctk.CTkSegmentedButton(
            body,
            values=["Video File", "Live Desktop"],
            variable=self.source_mode,
            command=lambda _: self._set_source_controls(),
            height=34,
            corner_radius=8,
            fg_color=BG_INPUT,
            selected_color=ACCENT_BLUE,
            selected_hover_color=ACCENT_BLUE_HOVER,
            unselected_color=BG_INPUT,
            unselected_hover_color="#1E293B",
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.source_segmented.grid(row=0, column=0, sticky="ew", pady=(0, 9))

        self.file_row = ctk.CTkFrame(body, fg_color="transparent")
        self.file_row.grid(row=1, column=0, sticky="ew")
        self.file_row.grid_columnconfigure(0, weight=1)
        self.file_entry = ctk.CTkEntry(
            self.file_row,
            textvariable=self.source_path,
            height=36,
            corner_radius=8,
            placeholder_text="Choose a video file...",
            border_color=BORDER_STRONG,
            fg_color=BG_INPUT,
            font=ctk.CTkFont(family=self.ui_font, size=12),
        )
        self.file_entry.grid(row=0, column=0, sticky="ew", padx=(0, 10))
        self.browse_button = ctk.CTkButton(
            self.file_row,
            text="Browse",
            command=self._browse,
            width=92,
            height=36,
            corner_radius=8,
            fg_color="#1E293B",
            hover_color="#2D3A52",
            text_color=TEXT_PRIMARY,
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.browse_button.grid(row=0, column=1)

        ctk.CTkLabel(
            body,
            textvariable=self.source_hint,
            text_color=TEXT_MUTED,
            anchor="w",
            justify="left",
            font=ctk.CTkFont(family=self.ui_font, size=11),
        ).grid(row=2, column=0, sticky="ew", pady=(6, 0))

        timeline = ctk.CTkFrame(
            body,
            fg_color=BG_INPUT,
            corner_radius=9,
            border_width=1,
            border_color=BORDER_SUBTLE,
        )
        timeline.grid(row=3, column=0, sticky="ew", pady=(12, 0))
        timeline.grid_columnconfigure(0, weight=1)

        tl_top = ctk.CTkFrame(timeline, fg_color="transparent")
        tl_top.grid(row=0, column=0, sticky="ew", padx=12, pady=(8, 4))
        tl_top.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            tl_top,
            text="PLAYBACK TIMELINE",
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
            text_color=TEXT_SECONDARY,
        ).grid(row=0, column=0, sticky="w")
        self.time_display = ctk.CTkLabel(
            tl_top,
            textvariable=self.time_label,
            font=ctk.CTkFont(family=self.mono_font, size=11, weight="bold"),
            text_color="#CBD5E1",
        )
        self.time_display.grid(row=0, column=1, sticky="e")

        self.seek_slider = ctk.CTkSlider(
            timeline,
            from_=0,
            to=1,
            variable=self.seek_position,
            command=self._seek_changed,
            height=18,
            fg_color="#1E293B",
            progress_color=ACCENT_BLUE,
            button_color="#F1F5F9",
            button_hover_color="#FFFFFF",
        )
        self.seek_slider.grid(row=1, column=0, sticky="ew", padx=12, pady=(2, 10))
        self.seek_slider.bind("<ButtonPress-1>", self._seek_started, add="+")
        self.seek_slider.bind("<ButtonRelease-1>", self._seek_commit, add="+")
        if hasattr(self.seek_slider, "_canvas"):
            self.seek_slider._canvas.bind("<ButtonPress-1>", self._seek_started, add="+")
            self.seek_slider._canvas.bind("<ButtonRelease-1>", self._seek_commit, add="+")

    def _build_settings_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "03", "Video & Audio Tuning")
        card.grid(row=0, column=1, sticky="nsew", padx=(8, 0))

        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="nsew", padx=18, pady=(0, 12))
        body.grid_columnconfigure(0, weight=1)

        ctk.CTkLabel(
            body,
            text="IMAGE PRESET",
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
            text_color=TEXT_SECONDARY,
        ).grid(row=0, column=0, sticky="w", pady=(0, 5))

        self.preset_menu = ctk.CTkOptionMenu(
            body,
            values=list(PRESETS),
            variable=self.preset,
            command=self._apply_preset,
            height=34,
            corner_radius=8,
            fg_color=BG_INPUT,
            button_color="#1E293B",
            button_hover_color="#2D3A52",
            dropdown_fg_color=BG_CARD_ALT,
            dropdown_hover_color="#253249",
            font=ctk.CTkFont(family=self.ui_font, size=12, weight="bold"),
        )
        self.preset_menu.grid(row=1, column=0, sticky="ew")

        self.preset_hint = tk.StringVar(value=PRESETS["Balanced"][2])
        ctk.CTkLabel(
            body,
            textvariable=self.preset_hint,
            text_color=TEXT_MUTED,
            anchor="w",
            justify="left",
            wraplength=360,
            font=ctk.CTkFont(family=self.ui_font, size=11),
        ).grid(row=2, column=0, sticky="ew", pady=(4, 8))

        fps_head = ctk.CTkFrame(body, fg_color="transparent")
        fps_head.grid(row=3, column=0, sticky="ew")
        fps_head.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            fps_head,
            text="TARGET FRAME RATE",
            text_color=TEXT_SECONDARY,
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
        ).grid(row=0, column=0, sticky="w")
        self.fps_pill = ctk.CTkLabel(
            fps_head,
            text="{} FPS".format(DEFAULT_FPS),
            width=58,
            height=20,
            corner_radius=6,
            fg_color="#172033",
            text_color="#93C5FD",
            font=ctk.CTkFont(family=self.mono_font, size=10, weight="bold"),
        )
        self.fps_pill.grid(row=0, column=1, sticky="e")

        self.fps_slider = ctk.CTkSlider(
            body,
            from_=8,
            to=30,
            number_of_steps=22,
            variable=self.fps,
            command=self._fps_changed,
            height=17,
            fg_color="#1E293B",
            progress_color=ACCENT_BLUE,
            button_color="#F1F5F9",
            button_hover_color="#FFFFFF",
        )
        self.fps_slider.grid(row=4, column=0, sticky="ew", pady=(4, 8))

        dither_head = ctk.CTkFrame(body, fg_color="transparent")
        dither_head.grid(row=5, column=0, sticky="ew")
        dither_head.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            dither_head,
            text="BAYER DITHERING",
            text_color=TEXT_SECONDARY,
            font=ctk.CTkFont(family=self.ui_font, size=10, weight="bold"),
        ).grid(row=0, column=0, sticky="w")
        self.dither_pill = ctk.CTkLabel(
            dither_head,
            text="45%",
            width=48,
            height=20,
            corner_radius=6,
            fg_color="#172033",
            text_color="#93C5FD",
            font=ctk.CTkFont(family=self.mono_font, size=10, weight="bold"),
        )
        self.dither_pill.grid(row=0, column=1, sticky="e")

        self.dither_slider = ctk.CTkSlider(
            body,
            from_=0,
            to=1,
            number_of_steps=20,
            variable=self.dither,
            command=self._dither_changed,
            height=17,
            fg_color="#1E293B",
            progress_color=ACCENT_BLUE,
            button_color="#F1F5F9",
            button_hover_color="#FFFFFF",
        )
        self.dither_slider.grid(row=6, column=0, sticky="ew", pady=(4, 8))

        ctk.CTkFrame(body, height=1, fg_color=BORDER_SUBTLE).grid(
            row=7, column=0, sticky="ew", pady=(0, 5)
        )

        self._switch(body, "Perceptual CIELAB palette LUT", self.use_lab_lut, 8, self._send_tune)
        self._switch(body, "Loop video file", self.loop, 9, self._send_restart_media)
        self._switch(body, "Stream audio (8 kHz UDP)", self.audio, 10, self._send_tune)
        self._switch(body, "Audio cleanup filter", self.audio_filter, 11, self._send_restart_media)

    def _switch(
        self,
        parent: ctk.CTkFrame,
        label: str,
        variable: tk.BooleanVar,
        row: int,
        command=None,
    ) -> None:
        ctk.CTkSwitch(
            parent,
            text=label,
            variable=variable,
            command=command,
            onvalue=True,
            offvalue=False,
            fg_color="#283548",
            progress_color=ACCENT_BLUE,
            button_color="#E2E8F0",
            button_hover_color="#FFFFFF",
            font=ctk.CTkFont(family=self.ui_font, size=12),
            text_color=TEXT_PRIMARY,
        ).grid(row=row, column=0, sticky="w", pady=(5, 0))

    def _metric_tile(
        self,
        parent: ctk.CTkFrame,
        column: int,
        title: str,
        value: tk.StringVar,
        width: int = 92,
    ) -> None:
        tile = ctk.CTkFrame(
            parent,
            fg_color=BG_INPUT,
            corner_radius=8,
            border_width=1,
            border_color=BORDER_SUBTLE,
            width=width,
            height=48,
        )
        tile.grid(row=0, column=column, padx=(6 if column else 0, 0))
        tile.grid_propagate(False)
        ctk.CTkLabel(
            tile,
            text=title,
            text_color=TEXT_MUTED,
            font=ctk.CTkFont(family=self.ui_font, size=8, weight="bold"),
        ).pack(anchor="w", padx=9, pady=(5, 0))
        ctk.CTkLabel(
            tile,
            textvariable=value,
            text_color=TEXT_PRIMARY,
            font=ctk.CTkFont(family=self.mono_font, size=13, weight="bold"),
        ).pack(anchor="w", padx=9, pady=(0, 4))

    def _set_connection_status(self, text: str, style_key: str) -> None:
        background, foreground, dot = CONNECTION_STYLES[style_key]
        self.connection_status.set("{}  {}".format(dot, text))
        self.connection_badge.configure(fg_color=background, text_color=foreground)

    def _update_start_button(self) -> None:
        can_start = (
            self.process is None
            and self.connected_ip == self.ip.get().strip()
        )
        if can_start:
            self.start_button.configure(
                state="normal",
                fg_color=ACCENT_GREEN,
                border_color=ACCENT_GREEN,
                text_color="#052E16",
            )
        else:
            self.start_button.configure(
                state="disabled",
                fg_color="#142922",
                border_color="#1F4035",
                text_color_disabled="#6EE7B7",
            )

    def _ip_changed(self, *_args) -> None:
        self.connection_request += 1
        self.connected_ip = None
        self.connect_button.configure(state="normal")
        self._set_connection_status("Disconnected", "Disconnected")
        self._update_start_button()

    def _discover(self) -> None:
        self.discover_button.configure(state="disabled")
        self._append_log("Scanning LAN via UDP :5002 & basicengine.local...")

        def worker() -> None:
            results = discover_receivers(timeout=1.6)
            self.messages.put(("discover", results))

        threading.Thread(target=worker, name="esp-discover", daemon=True).start()

    def _open_web_ui(self) -> None:
        ip = self.ip.get().strip()
        if ip:
            webbrowser.open("http://{}/".format(ip))

    def _post_control(self, key: str, value: str) -> None:
        ip = self.ip.get().strip()
        if not ip:
            return

        def worker() -> None:
            url = "http://{}/control".format(ip)
            data = urllib.parse.urlencode({key: value}).encode("utf-8")
            req = urllib.request.Request(url, data=data, method="POST")
            try:
                with urllib.request.urlopen(req, timeout=2.0):
                    pass
                self.messages.put(("ctrl_ok", (key, value)))
            except (urllib.error.URLError, OSError) as exc:
                self.messages.put(("ctrl_err", (key, str(exc))))

        threading.Thread(target=worker, daemon=True).start()

    def _send_hud_toggle(self) -> None:
        self._post_control("hud", "1" if self.hud_enabled.get() else "0")

    def _send_spi_change(self, label: str) -> None:
        mhz = label.split()[0]
        self._post_control("spi", mhz)

    def _send_pattern(self, label: str) -> None:
        mapping = {"Ready": "0", "Bars": "1", "Grid": "2"}
        self._post_control("pattern", mapping.get(label, "0"))

    def connect(self) -> None:
        ip = self.ip.get().strip()
        if not ip:
            return
        self.connection_request += 1
        request = self.connection_request
        self.connected_ip = None
        self._set_connection_status("Connecting...", "Connecting...")
        self.connect_button.configure(state="disabled")
        self._update_start_button()

        def probe() -> None:
            started_at = time.perf_counter()
            try:
                with socket.create_connection((ip, 5000), timeout=2.5):
                    latency_ms = round((time.perf_counter() - started_at) * 1000)
                if self._telem_sock is not None:
                    try:
                        self._telem_sock.sendto(b"BE_SUB", (ip, TELEMETRY_UDP_PORT))
                    except OSError:
                        pass
                result = (request, ip, latency_ms, None)
            except OSError as error:
                result = (request, ip, None, str(error))
            self.messages.put(("connection", result))

        threading.Thread(
            target=probe, name="esp8266-connection-probe", daemon=True
        ).start()

    def _send_live_cmd(self, payload: dict) -> bool:
        if self.process is None or self.process.poll() is not None:
            return False
        if self.process.stdin is None:
            return False
        try:
            self.process.stdin.write(json.dumps(payload) + "\n")
            self.process.stdin.flush()
            return True
        except (OSError, ValueError):
            return False

    def _send_tune(self) -> None:
        if self.process is None or self.process.poll() is not None:
            return
        self._send_live_cmd(
            {
                "cmd": "tune",
                "dither": round(float(self.dither.get()), 2),
                "lab": bool(self.use_lab_lut.get()),
                "no_eq": bool(self.no_eq),
                "audio": bool(self.audio.get()),
                "fps": int(round(float(self.fps.get()))),
            }
        )

    def _send_restart_media(self) -> None:
        if self.process is None or self.process.poll() is not None:
            return
        if self.source_mode.get() == "Video File":
            pos = float(self.seek_position.get())
            self._send_live_cmd(
                {
                    "cmd": "restart_media",
                    "sec": round(pos, 2),
                    "fps": int(round(float(self.fps.get()))),
                    "raw_audio": not bool(self.audio_filter.get()),
                    "loop": bool(self.loop.get()),
                    "audio": bool(self.audio.get()),
                }
            )
            self.stream_started_at = time.monotonic()
            self.stream_start_position = pos
        else:
            self._send_tune()

    def _apply_preset(self, name: str) -> None:
        dither, self.no_eq, hint = PRESETS[name]
        self.dither.set(dither)
        self._dither_changed(dither)
        self.preset_hint.set(hint)
        self._send_tune()

    def _fps_changed(self, value: float) -> None:
        self.fps_pill.configure(text="{:.0f} FPS".format(round(float(value))))
        if self.process is None or self.process.poll() is not None:
            return
        if self.source_mode.get() == "Live Desktop":
            self._send_tune()
        else:
            if self._fps_after_id is not None:
                self.after_cancel(self._fps_after_id)
            self._fps_after_id = self.after(350, self._send_restart_media)

    def _dither_changed(self, value: float) -> None:
        self.dither_pill.configure(text="{:02.0f}%".format(float(value) * 100))
        preset_dither = PRESETS[self.preset.get()][0]
        if abs(float(value) - preset_dither) > 0.001:
            self.preset_hint.set(
                "Custom dithering level; color and contrast follow the selected preset."
            )
        else:
            self.preset_hint.set(PRESETS[self.preset.get()][2])
        self._send_tune()

    def _set_source_controls(self) -> None:
        is_file = self.source_mode.get() == "Video File"
        state = "normal" if is_file else "disabled"
        self.file_entry.configure(state=state)
        self.browse_button.configure(state=state)
        self.seek_slider.configure(state=state)
        if is_file:
            self.source_hint.set(
                "Select an MP4, MKV, AVI, MOV, or WebM file to stream via FFmpeg."
            )
            if self.preset.get() == "Text & UI" and self._last_video_preset != "Text & UI":
                self.preset.set(self._last_video_preset)
                self._apply_preset(self._last_video_preset)
        else:
            if self.preset.get() != "Text & UI":
                self._last_video_preset = self.preset.get()
            self.preset.set("Text & UI")
            self._apply_preset("Text & UI")
            self.duration = 0
            self.seek_position.set(0)
            self._update_time_label()
            self.source_hint.set(
                "Live desktop via mss (0% dither default) + WASAPI loopback audio."
            )

    def _browse(self) -> None:
        filename = filedialog.askopenfilename(
            title="Select a video file",
            filetypes=[
                ("Video files", "*.mp4 *.mkv *.avi *.mov *.webm"),
                ("All files", "*.*"),
            ],
        )
        if not filename:
            return
        self.source_path.set(filename)
        self.duration = 0
        self.seek_position.set(0)
        self.seek_slider.configure(to=1)
        self._update_time_label()
        threading.Thread(
            target=self._probe_duration, args=(filename,), daemon=True
        ).start()

    def _probe_duration(self, filename: str) -> None:
        try:
            result = subprocess.run(
                [
                    "ffprobe", "-v", "error", "-show_entries", "format=duration",
                    "-of", "default=noprint_wrappers=1:nokey=1", filename,
                ],
                check=True,
                capture_output=True,
                text=True,
                timeout=15,
            )
            duration = float(result.stdout.strip())
            if duration <= 0:
                raise ValueError("The media duration is not valid.")
            self.messages.put(("duration", (filename, duration)))
        except (OSError, subprocess.SubprocessError, ValueError) as error:
            self.messages.put(("probe_error", (filename, str(error))))

    def _seek_changed(self, value: float) -> None:
        self.seek_position.set(float(value))
        self._update_time_label()
        if (
            not self.seeking
            and self.process is not None
            and self.source_mode.get() == "Video File"
        ):
            if self._seek_after_id is not None:
                self.after_cancel(self._seek_after_id)
            self._seek_after_id = self.after(120, self._commit_seek_now)

    def _seek_started(self, _event: tk.Event) -> None:
        self.seeking = True
        if self._seek_after_id is not None:
            self.after_cancel(self._seek_after_id)
            self._seek_after_id = None

    def _commit_seek_now(self) -> None:
        self._seek_after_id = None
        if self.process is None or self.source_mode.get() != "Video File":
            return
        pos = float(self.seek_position.get())
        self._append_log("Seeking to {}...".format(format_time(pos)))
        if self._send_live_cmd({"cmd": "seek", "sec": round(pos, 2)}):
            self.stream_started_at = time.monotonic()
            self.stream_start_position = pos
        else:
            self.pending_restart = True
            self._terminate_process()

    def _seek_commit(self, _event: tk.Event) -> None:
        self.seeking = False
        self._commit_seek_now()

    def _update_time_label(self) -> None:
        self.time_label.set(
            "{} / {}".format(
                format_time(self.seek_position.get()),
                format_time(self.duration),
            )
        )

    def _stream_command(self) -> list[str]:
        address = self.ip.get().strip()
        if not address:
            raise ValueError("Enter the ESP IP address.")
        if self.source_mode.get() == "Video File":
            source = self.source_path.get().strip()
            if not source or not Path(source).is_file():
                raise ValueError("Choose an existing video file.")
        else:
            source = "screen"

        python_executable = Path(sys.executable).with_name("python.exe")
        if not python_executable.is_file():
            python_executable = Path(sys.executable)
        command = [
            str(python_executable),
            "-u",
            str(APP_DIR / "streamer.py"),
            "--ip", address,
            "--source", source,
            "--fps", str(int(round(self.fps.get()))),
            "--dither-strength", "{:.2f}".format(self.dither.get()),
            "--telemetry-port", str(self._telem_port),
        ]
        if self.hud_enabled.get():
            command.append("--hud")
        if not self.use_lab_lut.get():
            command.append("--rgb-lut")
        if source != "screen":
            command.extend(["--start-sec", "{:.2f}".format(self.seek_position.get())])
            if self.loop.get():
                command.append("--loop")
        if not self.audio.get():
            command.append("--no-audio")
        elif not self.audio_filter.get():
            command.append("--raw-audio")
        if self.no_eq:
            command.append("--no-eq")
        return command

    def start_stream(self) -> None:
        if self.process is not None:
            return
        if self.connected_ip != self.ip.get().strip():
            self._append_log("Connect to the ESP-12F receiver before starting the stream.")
            return
        try:
            command = self._stream_command()
            self.process = subprocess.Popen(
                command,
                cwd=str(APP_DIR),
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
                bufsize=1,
                creationflags=(subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0),
            )
        except (OSError, ValueError) as error:
            self._append_log("Unable to start streamer: {}".format(error))
            return
        self.pending_restart = False
        self._set_streaming(True)
        self._append_log("Starting: " + subprocess.list2cmdline(command))
        self.stream_started_at = time.monotonic()
        self.stream_start_position = self.seek_position.get()
        threading.Thread(
            target=self._read_process_output, args=(self.process,), daemon=True
        ).start()

    def _read_process_output(self, process: subprocess.Popen) -> None:
        if process.stdout is not None:
            for line in process.stdout:
                self.messages.put(("output", line.rstrip()))
        return_code = process.wait()
        self.messages.put(("exit", (process, return_code)))

    def _handle_esp_udp(self, src_ip: str, payload: dict) -> None:
        msg_type = payload.get("type")
        if msg_type == "telem":
            fps = float(payload.get("fps", 0)) / 10.0
            t_kbps = float(payload.get("t_kbps", 0))
            v_kbps = float(payload.get("v_kbps", 0))
            spi_us = float(payload.get("spi_us", 0))
            read_us = float(payload.get("read_us", 0))
            swap_us = float(payload.get("swap_us", 0))
            heap_b = int(payload.get("heap", 0))
            heap_kb = heap_b / 1024.0
            rssi = int(payload.get("rssi", 0))
            adrop = int(payload.get("adrop", 0))
            agap = int(payload.get("agap", 0))

            self.esp_rssi_label.set("{} dB".format(rssi) if rssi else "AP")
            self.esp_heap_label.set("{:.1f}K".format(heap_kb))
            self.esp_spi_label.set("{:.0f}".format(spi_us))
            self.esp_drop_label.set("{}/{}".format(adrop, agap))

            self.spark_fps.push(fps, "{:.1f} FPS".format(fps))
            self.spark_kbps.push(t_kbps, "{:.0f} KB/s".format(t_kbps))
            self.spark_spi.push(spi_us, "{:.0f} µs".format(spi_us))
            self.spark_heap.push(heap_kb, "{:.1f} KB".format(heap_kb))

            self.telemetry_history.append(
                {
                    "ts": round(time.time(), 3),
                    "ip": src_ip,
                    "fps": fps,
                    "v_kbps": v_kbps,
                    "t_kbps": t_kbps,
                    "read_us": read_us,
                    "spi_us": spi_us,
                    "swap_us": swap_us,
                    "adrop": adrop,
                    "agap": agap,
                    "rssi": rssi,
                    "heap": heap_b,
                    "frag": int(payload.get("frag", 0)),
                    "spi_mhz": int(payload.get("spi_mhz", 0)),
                    "pal": int(payload.get("pal", 0)),
                }
            )
        elif msg_type == "input":
            src = payload.get("src", "?")
            if src == "ps2":
                self._append_log(
                    "[INPUT PS/2] sc=0x{:02X} ch={!r}".format(
                        int(payload.get("sc", 0)), payload.get("ch", "")
                    )
                )
            else:
                self._append_log(
                    "[INPUT PSX] btn=0x{:04X}".format(int(payload.get("btn", 0)))
                )

    def _poll_messages(self) -> None:
        self._update_playback_position()
        while True:
            try:
                kind, payload = self.messages.get_nowait()
            except queue.Empty:
                break
            if kind == "output":
                line = str(payload)
                self._append_log(line)
                match = STATS_PATTERN.search(line)
                if match:
                    self.fps_label.set(match.group(1))
                    self.bandwidth_label.set(match.group(2))
                    if match.group(3):
                        self.ratio_label.set(match.group(3))
                    if match.group(4):
                        self.audio_rate_label.set(match.group(4))
            elif kind == "esp_udp":
                src_ip, data = payload
                self._handle_esp_udp(src_ip, data)
            elif kind == "discover":
                self.discover_button.configure(state="normal")
                results = payload
                if results:
                    first = results[0]
                    ip = str(first.get("ip", ""))
                    if ip:
                        self.ip.set(ip)
                        self._append_log(
                            "Found {} ({}, v{}, {} MHz {})".format(
                                ip,
                                first.get("host", "basicengine.local"),
                                first.get("ver", "?"),
                                first.get("spi_mhz", "?"),
                                "PAL" if first.get("pal") else "NTSC",
                            )
                        )
                else:
                    self._append_log("No BASIC Engine receivers responded on UDP :5002.")
            elif kind == "ctrl_ok":
                key, value = payload
                self._append_log("Control updated: {}={}".format(key, value))
            elif kind == "ctrl_err":
                key, err = payload
                self._append_log("Control '{}' failed: {}".format(key, err))
            elif kind == "duration":
                filename, duration = payload
                if filename == self.source_path.get():
                    self.duration = duration
                    self.seek_slider.configure(to=max(duration, 1))
                    self._update_time_label()
                    self._append_log("Media duration: {}".format(format_time(duration)))
            elif kind == "probe_error":
                filename, error = payload
                if filename == self.source_path.get():
                    self._append_log("Could not read media duration: {}".format(error))
            elif kind == "connection":
                request, ip, latency_ms, error = payload
                if request != self.connection_request or ip != self.ip.get().strip():
                    continue
                self.connect_button.configure(state="normal")
                if error is None:
                    self.connected_ip = ip
                    self._set_connection_status(
                        "Connected ({} ms)".format(latency_ms), "Connected"
                    )
                    self._append_log(
                        "Connected to ESP-12F at {}:5000 ({} ms); telemetry subscribed.".format(
                            ip, latency_ms
                        )
                    )
                    self._save_ip(ip)
                else:
                    self.connected_ip = None
                    self._set_connection_status("Connection Failed", "Connection Failed")
                    self._append_log(
                        "Could not reach ESP-12F at {}:5000: {}".format(ip, error)
                    )
                self._update_start_button()
            elif kind == "exit":
                process, return_code = payload
                if process is self.process:
                    self.process = None
                    self._set_streaming(False)
                    if self.pending_restart:
                        self.pending_restart = False
                        self.start_stream()
                    elif return_code != 0:
                        self._append_log("Streamer exited with code {}.".format(return_code))
                    else:
                        self._append_log("Streamer stopped.")
        self.after(100, self._poll_messages)

    def _update_playback_position(self) -> None:
        if (
            self.process is None
            or self.seeking
            or self.source_mode.get() != "Video File"
            or self.duration <= 0
        ):
            return
        position = self.stream_start_position + time.monotonic() - self.stream_started_at
        if self.loop.get():
            position %= self.duration
        else:
            position = min(position, self.duration)
        self.seek_position.set(position)
        self._update_time_label()

    def _set_streaming(self, streaming: bool) -> None:
        if streaming:
            self.status.set("●  Streaming")
            self.status_badge.configure(fg_color="#052E16", text_color="#6EE7B7")
        else:
            self.status.set("●  Idle")
            self.status_badge.configure(fg_color="#1E293B", text_color="#CBD5E1")
            self.fps_label.set("--")
            self.bandwidth_label.set("--")
            self.ratio_label.set("--")
            self.audio_rate_label.set("--")
        self._update_start_button()
        if streaming:
            self.stop_button.configure(
                state="normal",
                fg_color=ACCENT_RED,
                border_color=ACCENT_RED,
                text_color="#FFFFFF",
            )
        else:
            self.stop_button.configure(
                state="disabled",
                fg_color="#2A171D",
                border_color="#47232E",
                text_color_disabled="#94A3B8",
            )

    def _export_csv(self) -> None:
        if not self.telemetry_history:
            self._append_log("No telemetry samples recorded yet.")
            return
        path = filedialog.asksaveasfilename(
            title="Export telemetry CSV",
            defaultextension=".csv",
            filetypes=[("CSV files", "*.csv")],
        )
        if not path:
            return
        rows = list(self.telemetry_history)
        try:
            with open(path, "w", newline="", encoding="utf-8") as fh:
                writer = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
                writer.writeheader()
                writer.writerows(rows)
            self._append_log("Exported {} telemetry samples to {}".format(len(rows), path))
        except OSError as exc:
            self._append_log("CSV export failed: {}".format(exc))

    def _export_json(self) -> None:
        if not self.telemetry_history:
            self._append_log("No telemetry samples recorded yet.")
            return
        path = filedialog.asksaveasfilename(
            title="Export telemetry JSON",
            defaultextension=".json",
            filetypes=[("JSON files", "*.json")],
        )
        if not path:
            return
        rows = list(self.telemetry_history)
        try:
            with open(path, "w", encoding="utf-8") as fh:
                json.dump(rows, fh, indent=2)
                fh.write("\n")
            self._append_log("Exported {} telemetry samples to {}".format(len(rows), path))
        except OSError as exc:
            self._append_log("JSON export failed: {}".format(exc))

    def _terminate_process(self) -> None:
        if self.process is not None and self.process.poll() is None:
            self.process.terminate()

    def stop_stream(self) -> None:
        self.pending_restart = False
        if self.process is not None:
            self._append_log("Stopping stream...")
            self._terminate_process()

    def _append_log(self, message: str) -> None:
        self.log.configure(state="normal")
        self.log.insert("end", message + "\n")
        self.log.see("end")
        self.log.configure(state="disabled")

    def _copy_log(self) -> None:
        text = self.log.get("1.0", "end").strip()
        if text:
            self.clipboard_clear()
            self.clipboard_append(text)
            self._append_log("Log copied to clipboard.")

    def _clear_log(self) -> None:
        self.log.configure(state="normal")
        self.log.delete("1.0", "end")
        self.log.configure(state="disabled")

    def _close(self) -> None:
        self.pending_restart = False
        self._telem_stop.set()
        if self._telem_sock is not None:
            try:
                self._telem_sock.close()
            except OSError:
                pass
        self._terminate_process()
        self.after(150, self.destroy)


if __name__ == "__main__":
    StreamerApp().mainloop()
