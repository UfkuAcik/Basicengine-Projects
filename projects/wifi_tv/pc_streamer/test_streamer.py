"""Unit tests and benchmark for BASIC Engine Wi-Fi TV streamer v1.0."""

from pathlib import Path
import py_compile
import subprocess
import sys
import time

import numpy as np

PC_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(PC_DIR))

import streamer  # noqa: E402


def esp_decode_rle_row(src: bytes) -> bytes:
    """Exact mirror of ESP-12F decodeRleRowFromBuf()."""
    rle_len = len(src)
    src_pos = 0
    out = bytearray()
    while src_pos < rle_len:
        control = src[src_pos]
        src_pos += 1
        if control < 128:
            lit_len = control + 1
            assert src_pos + lit_len <= rle_len, "literal overrun"
            assert len(out) + lit_len <= 256, "literal output overrun"
            out.extend(src[src_pos : src_pos + lit_len])
            src_pos += lit_len
        else:
            run_len = control - 126
            assert src_pos < rle_len, "run missing pixel"
            assert len(out) + run_len <= 256, "run output overrun"
            pixel = src[src_pos]
            src_pos += 1
            out.extend([pixel] * run_len)
    assert len(out) == 256, f"decoded row length {len(out)} != 256"
    return bytes(out)


def main() -> int:
    # 1. Compile check both Python scripts
    py_compile.compile(str(PC_DIR / "streamer.py"), doraise=True)
    py_compile.compile(str(PC_DIR / "gui.py"), doraise=True)
    print("[OK] py_compile passed for streamer.py and gui.py")

    # 2. CLI --help check
    subprocess.run(
        [sys.executable, str(PC_DIR / "streamer.py"), "--help"],
        check=True,
        stdout=subprocess.DEVNULL,
    )
    print("[OK] streamer.py --help exited 0")

    # 3. RLE round-trip edge cases
    rng = np.random.default_rng(42)
    cases = [
        ("all_zero_256", np.zeros(256, dtype=np.uint8)),
        ("all_ff_256", np.full(256, 255, dtype=np.uint8)),
        ("run_129_plus_127", np.array([7] * 129 + [9] * 127, dtype=np.uint8)),
        ("two_byte_pairs", np.repeat(np.arange(128, dtype=np.uint8), 2)),
        ("three_byte_runs", np.array(([1, 1, 1, 2, 2, 2] * 43)[:256], dtype=np.uint8)),
        ("alternating", np.tile(np.array([0, 255], dtype=np.uint8), 128)),
        ("ramp_0_255", np.arange(256, dtype=np.uint8)),
        (
            "lit_128_then_run_128",
            np.concatenate([np.arange(128, dtype=np.uint8), np.full(128, 42, dtype=np.uint8)]),
        ),
    ]
    # Exhaustive run lengths 1..256 at offset 0 and offset 1
    for run_len in range(1, 257):
        cases.append(
            (
                f"run_off0_{run_len}",
                np.array([0xAA] * run_len + [0x55] * (256 - run_len), dtype=np.uint8),
            )
        )
    for run_len in range(1, 256):
        cases.append(
            (
                f"run_off1_{run_len}",
                np.array(
                    [0x33] + [0xAA] * run_len + [0x55] * (255 - run_len),
                    dtype=np.uint8,
                ),
            )
        )
    # Literal + run boundary combinations around 127..131
    for lit_len in (127, 128, 129, 130, 131):
        lit = np.arange(lit_len, dtype=np.uint8)
        for run_len in (127, 128, 129, 130, 131):
            if lit_len + run_len > 256:
                continue
            rem = 256 - lit_len - run_len
            cases.append(
                (
                    f"lit{lit_len}_run{run_len}",
                    np.concatenate(
                        [
                            lit,
                            np.full(run_len, 0x42, dtype=np.uint8),
                            np.full(rem, 0x99, dtype=np.uint8),
                        ]
                    ),
                )
            )
    for i in range(50):
        cases.append((f"rand_{i}", rng.integers(0, 256, size=256, dtype=np.uint8)))

    for name, arr in cases:
        enc = streamer.encode_row_rle(arr)
        assert len(enc) <= 320, f"{name}: RLE len {len(enc)} > MaxRleRowBytes(320)"
        dec = esp_decode_rle_row(enc)
        assert dec == arr.tobytes(), f"{name}: mismatch!"
        # Also verify bytes input path
        assert streamer.encode_row_rle(arr.tobytes()) == enc
    print(f"[OK] RLE round-trip exact match on {len(cases)} cases (all <= 320 B)")

    # 4. Benchmark full-frame 192-row RLE encoding speed
    frame = rng.integers(0, 256, size=(192, 256), dtype=np.uint8)
    # Add some realistic flat regions
    frame[0:60, :] = 12
    frame[100:140, 20:200] = 99
    t0 = time.perf_counter()
    for _ in range(20):
        pkt = streamer.encode_video_packet(frame, None, 1, True, single_buffer=True)
    dt_ms = (time.perf_counter() - t0) * 1000.0 / 20.0
    assert pkt[0] == 0x04 and pkt[2] == 0x03, f"bad header: {pkt[:5]!r}"
    print(f"[OK] Full-frame 192-row RLE encode: {dt_ms:.2f} ms/frame (pkt={len(pkt)} B)")

    # 5. Empty-delta packet & control packet verification
    empty_pkt = streamer.encode_video_packet(frame, frame.copy(), 2, False, single_buffer=True)
    assert len(empty_pkt) == 5 and empty_pkt == bytes((0x04, 2, 0x03, 0, 0))
    ctrl = streamer.build_control_packet(streamer.CTRL_SPI_MHZ, 14)
    assert ctrl == bytes((0x05, 0x03, 14, 0))
    print("[OK] 2-frame empty delta (5 B) & control packet (0x05) verified")

    # 6. CIELAB LUT build & cache check
    t0 = time.perf_counter()
    lut = streamer.load_or_create_lut(perceptual_lab=True)
    dt_lut = (time.perf_counter() - t0) * 1000.0
    assert lut.shape == (32, 32, 32) and lut.dtype == np.uint8
    print(f"[OK] CIELAB LUT shape={lut.shape} dtype={lut.dtype} ({dt_lut:.1f} ms)")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
