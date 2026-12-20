#!/usr/bin/env python3
"""Dark desktop interface for the BASIC Engine Wi-Fi TV streamer."""

from __future__ import annotations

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

import customtkinter as ctk


STREAM_FPS = 15
PRESETS = {
    "Text & UI": (
        0.0,
        True,
        "No dithering or color boost. Best for text and desktop interfaces.",
    ),
    "Balanced": (
        0.35,
        False,
        "Light dithering with a small contrast and color boost.",
    ),
    "Color Gradients": (
        0.5,
        False,
        "More dithering to smooth color gradients in photos and video.",
    ),
}
FPS_PATTERN = re.compile(r"FPS=([0-9.]+).*total_KB/s=([0-9.]+)")
APP_DIR = Path(__file__).resolve().parent
CONNECTION_COLORS = {
    "Disconnected": ("#29303b", "#cbd5e1"),
    "Connecting...": ("#78350f", "#fcd34d"),
    "Connected": ("#14532d", "#86efac"),
    "Connection Failed": ("#7f1d1d", "#fca5a5"),
}


def format_time(seconds: float) -> str:
    total_seconds = max(0, int(seconds))
    return "{:02d}:{:02d}".format(total_seconds // 60, total_seconds % 60)


class StreamerApp(ctk.CTk):
    def __init__(self) -> None:
        super().__init__()
        ctk.set_appearance_mode("dark")
        ctk.set_default_color_theme("dark-blue")

        self.title("BASIC Engine Wi-Fi TV Streamer")
        self.geometry("1180x850")
        self.minsize(1000, 760)
        self.configure(fg_color="#101318")

        self.ip = tk.StringVar(value=self._load_saved_ip())
        self.source_mode = tk.StringVar(value="Video File")
        self.source_path = tk.StringVar()
        self.preset = tk.StringVar(value="Balanced")
        self.dither = tk.DoubleVar(value=0.35)
        self.no_eq = False
        self.loop = tk.BooleanVar(value=False)
        self.audio = tk.BooleanVar(value=True)
        self.audio_filter = tk.BooleanVar(value=True)
        self.seek_position = tk.DoubleVar(value=0)
        self.status = tk.StringVar(value="Idle")
        self.connection_status = tk.StringVar(value="Disconnected")
        self.time_label = tk.StringVar(value="00:00 / 00:00")
        self.fps_label = tk.StringVar(value="--")
        self.bandwidth_label = tk.StringVar(value="--")

        self.duration = 0.0
        self.stream_started_at = 0.0
        self.stream_start_position = 0.0
        self.seeking = False
        self.process: subprocess.Popen | None = None
        self.pending_restart = False
        self.messages: queue.Queue[tuple[str, object]] = queue.Queue()
        self.connected_ip: str | None = None
        self.connection_request = 0

        self._build_layout()
        self.ip.trace_add("write", self._ip_changed)
        if hasattr(self, "_startup_error"):
            self._append_log(self._startup_error)
        self._update_start_button()
        self._set_source_controls()
        self.after(120, self._poll_messages)
        self.protocol("WM_DELETE_WINDOW", self._close)

    def _load_saved_ip(self) -> str:
        state_path = APP_DIR / ".gui_state.json"
        try:
            with state_path.open("r", encoding="utf-8") as state_file:
                state = json.load(state_file)
        except FileNotFoundError:
            return "192.168.1.4"
        except (OSError, ValueError) as error:
            self._startup_error = "Could not load saved ESP IP: {}".format(error)
            return "192.168.1.4"
        saved_ip = state.get("ip") if isinstance(state, dict) else None
        return saved_ip if isinstance(saved_ip, str) and saved_ip else "192.168.1.4"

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
        self.grid_rowconfigure(3, weight=1)

        header = ctk.CTkFrame(self, fg_color="transparent")
        header.grid(row=0, column=0, sticky="ew", padx=28, pady=(22, 14))
        header.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            header,
            text="BASIC Engine Wi-Fi TV Streamer",
            font=ctk.CTkFont(size=25, weight="bold"),
            text_color="#f0f3f8",
        ).grid(row=0, column=0, sticky="w")
        self.status_badge = ctk.CTkLabel(
            header,
            textvariable=self.status,
            width=112,
            height=30,
            corner_radius=15,
            fg_color="#29303b",
            text_color="#cbd5e1",
            font=ctk.CTkFont(size=13, weight="bold"),
        )
        self.status_badge.grid(row=0, column=1, sticky="e")
        ctk.CTkLabel(
            header,
            text="Stream 256 x 192 video at 15 FPS with 5-bit audio output",
            font=ctk.CTkFont(size=13),
            text_color="#8c96a6",
        ).grid(row=1, column=0, sticky="w", pady=(5, 0))

        cards = ctk.CTkFrame(self, fg_color="transparent")
        cards.grid(row=1, column=0, sticky="ew", padx=28, pady=(0, 14))
        cards.grid_columnconfigure(0, weight=1, uniform="cards")
        cards.grid_columnconfigure(1, weight=2, uniform="cards")
        cards.grid_columnconfigure(2, weight=1, uniform="cards")
        cards.grid_rowconfigure(0, weight=1)
        self._build_connection_card(cards)
        self._build_media_card(cards)
        self._build_settings_card(cards)

        controls = ctk.CTkFrame(self, fg_color="#171c24", corner_radius=14)
        controls.grid(row=2, column=0, sticky="ew", padx=28, pady=(0, 14))
        controls.grid_columnconfigure(0, weight=1)
        buttons = ctk.CTkFrame(controls, fg_color="transparent")
        buttons.grid(row=0, column=0, sticky="w", padx=16, pady=14)
        self.start_button = ctk.CTkButton(
            buttons,
            text="Start Stream",
            command=self.start_stream,
            width=150,
            height=42,
            fg_color="#16834a",
            hover_color="#116b3c",
            font=ctk.CTkFont(size=14, weight="bold"),
        )
        self.start_button.grid(row=0, column=0, padx=(0, 10))
        self.stop_button = ctk.CTkButton(
            buttons,
            text="Stop",
            command=self.stop_stream,
            width=92,
            height=42,
            fg_color="#b83d46",
            hover_color="#96313a",
            state="disabled",
            font=ctk.CTkFont(size=14, weight="bold"),
        )
        self.stop_button.grid(row=0, column=1)

        metrics = ctk.CTkFrame(controls, fg_color="transparent")
        metrics.grid(row=0, column=1, sticky="e", padx=16, pady=10)
        self._metric_card(metrics, 0, "LIVE FPS", self.fps_label)
        self._metric_card(metrics, 1, "NETWORK KB/S", self.bandwidth_label)

        log_card = ctk.CTkFrame(self, fg_color="#171c24", corner_radius=14)
        log_card.grid(row=3, column=0, sticky="nsew", padx=28, pady=(0, 22))
        log_card.grid_rowconfigure(1, weight=1)
        log_card.grid_columnconfigure(0, weight=1)
        log_header = ctk.CTkFrame(log_card, fg_color="transparent")
        log_header.grid(row=0, column=0, sticky="ew", padx=16, pady=(12, 4))
        log_header.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            log_header,
            text="STREAM LOG",
            font=ctk.CTkFont(size=11, weight="bold"),
            text_color="#8c96a6",
        ).grid(row=0, column=0, sticky="w")
        ctk.CTkButton(
            log_header,
            text="Clear",
            command=self._clear_log,
            width=58,
            height=25,
            fg_color="#252c37",
            hover_color="#333d4b",
            font=ctk.CTkFont(size=11),
        ).grid(row=0, column=1, sticky="e")
        self.log = ctk.CTkTextbox(
            log_card,
            fg_color="#0d1117",
            text_color="#c9d1d9",
            border_width=1,
            border_color="#252c37",
            corner_radius=9,
            font=ctk.CTkFont(family="Consolas", size=12),
            wrap="word",
        )
        self.log.grid(row=1, column=0, sticky="nsew", padx=14, pady=(4, 14))
        self._append_log(
            "Ready. Enter your ESP8266 Wi-Fi IP address and click Connect."
        )

    def _card(self, parent: ctk.CTkFrame, title: str) -> ctk.CTkFrame:
        card = ctk.CTkFrame(
            parent,
            fg_color="#171c24",
            corner_radius=14,
            border_width=1,
            border_color="#242b35",
        )
        card.grid_rowconfigure(1, weight=1)
        card.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            card,
            text=title,
            font=ctk.CTkFont(size=15, weight="bold"),
            text_color="#edf1f7",
        ).grid(row=0, column=0, sticky="w", padx=16, pady=(15, 10))
        return card

    def _build_connection_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "01  Connection")
        card.grid(row=0, column=0, sticky="nsew", padx=(0, 8))
        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="new", padx=16, pady=(0, 16))
        body.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            body, text="ESP IP ADDRESS", font=ctk.CTkFont(size=10, weight="bold"),
            text_color="#8c96a6",
        ).grid(row=0, column=0, sticky="w", pady=(0, 7))
        ip_row = ctk.CTkFrame(body, fg_color="transparent")
        ip_row.grid(row=1, column=0, sticky="ew")
        ip_row.grid_columnconfigure(0, weight=1)
        self.ip_entry = ctk.CTkEntry(
            ip_row,
            textvariable=self.ip,
            height=38,
            placeholder_text="192.168.1.4",
            border_color="#333d4b",
            fg_color="#10141b",
        )
        self.ip_entry.grid(row=0, column=0, sticky="ew", padx=(0, 8))
        self.connect_button = ctk.CTkButton(
            ip_row,
            text="Connect",
            command=self.connect,
            width=92,
            height=38,
            fg_color="#2563eb",
            hover_color="#1d4ed8",
        )
        self.connect_button.grid(row=0, column=1)
        self.connection_badge = ctk.CTkLabel(
            body,
            textvariable=self.connection_status,
            width=150,
            height=28,
            corner_radius=14,
            fg_color=CONNECTION_COLORS["Disconnected"][0],
            text_color=CONNECTION_COLORS["Disconnected"][1],
            font=ctk.CTkFont(size=12, weight="bold"),
        )
        self.connection_badge.grid(row=2, column=0, sticky="w", pady=(10, 0))
        ctk.CTkLabel(
            body,
            text="TCP video: 5000   UDP audio: 5001",
            text_color="#778293",
            font=ctk.CTkFont(size=11),
        ).grid(row=3, column=0, sticky="w", pady=(10, 0))

    def _set_connection_status(self, text: str, style_key: str) -> None:
        self.connection_status.set(text)
        background, foreground = CONNECTION_COLORS[style_key]
        self.connection_badge.configure(
            fg_color=background, text_color=foreground
        )

    def _update_start_button(self) -> None:
        can_start = (
            self.process is None
            and self.connected_ip == self.ip.get().strip()
        )
        self.start_button.configure(state="normal" if can_start else "disabled")

    def _ip_changed(self, *_args) -> None:
        self.connection_request += 1
        self.connected_ip = None
        self.connect_button.configure(state="normal")
        self._set_connection_status("Disconnected", "Disconnected")
        self._update_start_button()

    def connect(self) -> None:
        ip = self.ip.get().strip()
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
                result = (request, ip, latency_ms, None)
            except OSError as error:
                result = (request, ip, None, str(error))
            self.messages.put(("connection", result))

        threading.Thread(
            target=probe, name="esp8266-connection-probe", daemon=True
        ).start()

    def _build_media_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "02  Media Source & Timeline")
        card.grid(row=0, column=1, sticky="nsew", padx=8)
        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="new", padx=16, pady=(0, 16))
        body.grid_columnconfigure(0, weight=1)
        self.source_menu = ctk.CTkOptionMenu(
            body,
            values=["Video File", "Live Desktop"],
            variable=self.source_mode,
            command=lambda _: self._set_source_controls(),
            height=34,
            fg_color="#252c37",
            button_color="#343e4c",
            button_hover_color="#414d5e",
        )
        self.source_menu.grid(row=0, column=0, sticky="ew", pady=(0, 12))

        self.file_row = ctk.CTkFrame(body, fg_color="transparent")
        self.file_row.grid(row=1, column=0, sticky="ew")
        self.file_row.grid_columnconfigure(0, weight=1)
        self.file_entry = ctk.CTkEntry(
            self.file_row,
            textvariable=self.source_path,
            height=36,
            placeholder_text="Choose a video file",
            border_color="#333d4b",
            fg_color="#10141b",
        )
        self.file_entry.grid(row=0, column=0, sticky="ew", padx=(0, 8))
        self.browse_button = ctk.CTkButton(
            self.file_row,
            text="Browse",
            command=self._browse,
            width=82,
            height=36,
            fg_color="#29313d",
            hover_color="#394453",
        )
        self.browse_button.grid(row=0, column=1)

        timeline = ctk.CTkFrame(body, fg_color="transparent")
        timeline.grid(row=2, column=0, sticky="ew", pady=(15, 0))
        timeline.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            timeline,
            text="TIMELINE",
            font=ctk.CTkFont(size=10, weight="bold"),
            text_color="#8c96a6",
        ).grid(row=0, column=0, sticky="w")
        self.time_display = ctk.CTkLabel(
            timeline,
            textvariable=self.time_label,
            font=ctk.CTkFont(family="Consolas", size=11),
            text_color="#bac3d0",
        )
        self.time_display.grid(row=0, column=1, sticky="e")
        self.seek_slider = ctk.CTkSlider(
            timeline,
            from_=0,
            to=1,
            variable=self.seek_position,
            command=self._seek_changed,
            height=18,
            progress_color="#4c8bf5",
            button_color="#dce8ff",
            button_hover_color="#ffffff",
        )
        self.seek_slider.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(8, 0))
        self.seek_slider.bind("<ButtonPress-1>", self._seek_started)
        self.seek_slider.bind("<ButtonRelease-1>", self._seek_commit)

    def _build_settings_card(self, parent: ctk.CTkFrame) -> None:
        card = self._card(parent, "03  Stream Settings")
        card.grid(row=0, column=2, sticky="nsew", padx=(8, 0))
        body = ctk.CTkFrame(card, fg_color="transparent")
        body.grid(row=1, column=0, sticky="new", padx=16, pady=(0, 14))
        body.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            body,
            text="IMAGE PRESET",
            font=ctk.CTkFont(size=10, weight="bold"),
            text_color="#8c96a6",
        ).grid(row=0, column=0, sticky="w", pady=(0, 6))
        self.preset_menu = ctk.CTkOptionMenu(
            body,
            values=list(PRESETS),
            variable=self.preset,
            command=self._apply_preset,
            height=34,
            fg_color="#252c37",
            button_color="#343e4c",
            button_hover_color="#414d5e",
        )
        self.preset_menu.grid(row=1, column=0, sticky="ew")
        self.preset_hint = tk.StringVar(value=PRESETS["Balanced"][2])
        ctk.CTkLabel(
            body,
            textvariable=self.preset_hint,
            text_color="#8c96a6",
            anchor="w",
            justify="left",
            wraplength=250,
            font=ctk.CTkFont(size=10),
        ).grid(row=2, column=0, sticky="ew", pady=(6, 0))
        self.dither_text = ctk.CTkLabel(
            body, text="Color dithering  35%", text_color="#bac3d0", anchor="w",
            font=ctk.CTkFont(size=12),
        )
        self.dither_text.grid(row=3, column=0, sticky="ew", pady=(12, 0))
        self.dither_slider = ctk.CTkSlider(
            body, from_=0, to=1, number_of_steps=20, variable=self.dither,
            command=self._dither_changed, height=17,
        )
        self.dither_slider.grid(row=4, column=0, sticky="ew", pady=(4, 5))
        self._switch(body, "Loop video", self.loop, 5)
        self._switch(body, "Audio", self.audio, 6)
        self._switch(body, "Audio cleanup", self.audio_filter, 7)
        ctk.CTkLabel(
            body,
            text="Cuts rumble and hiss, then evens out volume before 5-bit output.",
            text_color="#8c96a6",
            anchor="w",
            justify="left",
            wraplength=250,
            font=ctk.CTkFont(size=10),
        ).grid(row=8, column=0, sticky="ew", pady=(3, 0))

    def _switch(
        self, parent: ctk.CTkFrame, label: str, variable: tk.BooleanVar, row: int
    ) -> None:
        ctk.CTkSwitch(
            parent,
            text=label,
            variable=variable,
            onvalue=True,
            offvalue=False,
            progress_color="#3983ee",
            font=ctk.CTkFont(size=12),
        ).grid(row=row, column=0, sticky="w", pady=(7, 0))

    def _metric_card(
        self, parent: ctk.CTkFrame, column: int, title: str, value: tk.StringVar
    ) -> None:
        card = ctk.CTkFrame(parent, fg_color="#202630", corner_radius=10)
        card.grid(row=0, column=column, padx=(10 if column else 0, 0))
        ctk.CTkLabel(
            card, text=title, text_color="#8c96a6",
            font=ctk.CTkFont(size=9, weight="bold"),
        ).pack(anchor="w", padx=12, pady=(7, 0))
        ctk.CTkLabel(
            card, textvariable=value, text_color="#f1f5f9",
            font=ctk.CTkFont(size=17, weight="bold"),
        ).pack(anchor="w", padx=12, pady=(0, 7))

    def _apply_preset(self, name: str) -> None:
        dither, self.no_eq, hint = PRESETS[name]
        self.dither.set(dither)
        self._dither_changed(dither)
        self.preset_hint.set(hint)

    def _dither_changed(self, value: float) -> None:
        self.dither_text.configure(
            text="Color dithering  {:02.0f}%".format(float(value) * 100)
        )
        preset_dither = PRESETS[self.preset.get()][0]
        if abs(float(value) - preset_dither) > 0.001:
            self.preset_hint.set(
                "Dithering is adjusted manually; color and contrast follow the selected preset."
            )
        else:
            self.preset_hint.set(PRESETS[self.preset.get()][2])

    def _set_source_controls(self) -> None:
        is_file = self.source_mode.get() == "Video File"
        state = "normal" if is_file else "disabled"
        self.file_entry.configure(state=state)
        self.browse_button.configure(state=state)
        self.seek_slider.configure(state=state)
        if not is_file:
            self.duration = 0
            self.seek_position.set(0)
            self._update_time_label()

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

    def _seek_started(self, _event: tk.Event) -> None:
        self.seeking = True

    def _seek_commit(self, _event: tk.Event) -> None:
        self.seeking = False
        if self.process is not None and self.source_mode.get() == "Video File":
            self.pending_restart = True
            self._append_log("Seeking to {}...".format(format_time(self.seek_position.get())))
            self._terminate_process()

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
            "--fps", str(STREAM_FPS),
            "--dither-strength", "{:.2f}".format(self.dither.get()),
        ]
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
            self._append_log("Connect to the ESP8266 before starting the stream.")
            return
        try:
            command = self._stream_command()
            self.process = subprocess.Popen(
                command,
                cwd=str(APP_DIR),
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
                bufsize=1,
                creationflags=(
                    subprocess.CREATE_NO_WINDOW
                    if os.name == "nt"
                    else 0
                ),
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
                match = FPS_PATTERN.search(line)
                if match:
                    self.fps_label.set(match.group(1))
                    self.bandwidth_label.set(match.group(2))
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
                if (
                    request != self.connection_request
                    or ip != self.ip.get().strip()
                ):
                    continue
                self.connect_button.configure(state="normal")
                if error is None:
                    self.connected_ip = ip
                    self._set_connection_status(
                        "Connected ({} ms)".format(latency_ms), "Connected"
                    )
                    self._append_log(
                        "Connected to ESP8266 at {}:5000 ({} ms).".format(
                            ip, latency_ms
                        )
                    )
                    self._save_ip(ip)
                else:
                    self.connected_ip = None
                    self._set_connection_status(
                        "Connection Failed", "Connection Failed"
                    )
                    self._append_log(
                        "Could not reach ESP8266 at {}:5000: {}".format(ip, error)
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
        self.after(120, self._poll_messages)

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
        self.status.set("Streaming" if streaming else "Idle")
        self.status_badge.configure(
            fg_color="#14532d" if streaming else "#29303b",
            text_color="#86efac" if streaming else "#cbd5e1",
        )
        self._update_start_button()
        self.stop_button.configure(state="normal" if streaming else "disabled")
        if not streaming:
            self.fps_label.set("--")
            self.bandwidth_label.set("--")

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

    def _clear_log(self) -> None:
        self.log.configure(state="normal")
        self.log.delete("1.0", "end")
        self.log.configure(state="disabled")

    def _close(self) -> None:
        self.pending_restart = False
        self._terminate_process()
        self.after(150, self.destroy)


if __name__ == "__main__":
    StreamerApp().mainloop()
