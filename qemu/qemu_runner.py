#!/usr/bin/env python3
"""Python watch preview for backend testing; does not execute firmware or LVGL.

The filename is retained for existing callers. Use run_firmware.py for real QEMU.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Optional


WIDTH = 240
HEIGHT = 240
BG = (11, 16, 32)


@dataclass
class FrameState:
    time_text: str
    date: str
    weather: str
    temperature_c: int
    steps: int
    heart_rate: int
    battery: int
    ai_message: str

    @classmethod
    def from_payload(cls, payload: dict[str, Any]) -> "FrameState":
        data = payload.get("data", payload)
        return cls(
            time_text=str(data.get("time", "--:--")),
            date=str(data.get("date", "Unknown date")),
            weather=str(data.get("weather", "Offline")),
            temperature_c=int(data.get("temperature_c", 0)),
            steps=int(data.get("steps", 0)),
            heart_rate=int(data.get("heart_rate", 0)),
            battery=int(data.get("battery", 0)),
            ai_message=str(data.get("ai_message", "Connect to the AIWatch backend.")),
        )


def _get_json(url: str, timeout: float = 2.0) -> dict[str, Any]:
    request = urllib.request.Request(url, headers={"Accept": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        body = response.read().decode("utf-8")
    decoded = json.loads(body)
    if not isinstance(decoded, dict):
        raise ValueError("backend response must be a JSON object")
    return decoded


def _urls(backend_url: str) -> tuple[str, str]:
    base = backend_url.rstrip("/")
    if base.endswith("/api/v1/watch/state"):
        state_url = base
        health_url = base[: -len("/watch/state")] + "/health"
    else:
        state_url = base + "/api/v1/watch/state"
        health_url = base + "/api/v1/health"
    return health_url, state_url


FONT: dict[str, tuple[str, ...]] = {
    "0": ("111", "101", "101", "101", "111"),
    "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"),
    "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"),
    "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"),
    "7": ("111", "001", "010", "010", "010"),
    "8": ("111", "101", "111", "101", "111"),
    "9": ("111", "101", "111", "001", "111"),
    ":": ("0", "1", "0", "1", "0"),
    "-": ("000", "000", "111", "000", "000"),
    "A": ("010", "101", "111", "101", "101"),
    "B": ("110", "101", "110", "101", "110"),
    "C": ("111", "100", "100", "100", "111"),
    "D": ("110", "101", "101", "101", "110"),
    "E": ("111", "100", "110", "100", "111"),
    "F": ("111", "100", "110", "100", "100"),
    "I": ("111", "010", "010", "010", "111"),
    "L": ("100", "100", "100", "100", "111"),
    "O": ("111", "101", "101", "101", "111"),
    "P": ("110", "101", "110", "100", "100"),
    "S": ("111", "100", "111", "001", "111"),
    "T": ("111", "010", "010", "010", "010"),
    "W": ("101", "101", "111", "111", "101"),
    "%": ("101", "001", "010", "100", "101"),
    " ": ("0", "0", "0", "0", "0"),
}


def _canvas() -> list[list[tuple[int, int, int]]]:
    return [[BG for _ in range(WIDTH)] for _ in range(HEIGHT)]


def _rect(pixels: list[list[tuple[int, int, int]]], x: int, y: int, w: int, h: int,
          color: tuple[int, int, int]) -> None:
    for yy in range(max(0, y), min(HEIGHT, y + h)):
        row = pixels[yy]
        for xx in range(max(0, x), min(WIDTH, x + w)):
            row[xx] = color


def _text(pixels: list[list[tuple[int, int, int]]], value: str, x: int, y: int,
          scale: int, color: tuple[int, int, int], max_chars: int = 30) -> None:
    cursor = x
    for char in value.upper()[:max_chars]:
        glyph = FONT.get(char, FONT[" "])
        for row, pattern in enumerate(glyph):
            for column, bit in enumerate(pattern):
                if bit == "1":
                    _rect(pixels, cursor + column * scale, y + row * scale,
                          scale, scale, color)
        cursor += (len(glyph[0]) + 1) * scale


def render_frame(state: FrameState, output: Path) -> None:
    pixels = _canvas()
    _text(pixels, "AIWATCH", 16, 10, 2, (145, 164, 204))
    _text(pixels, state.time_text, 67, 38, 7, (245, 247, 255))
    _text(pixels, state.date, 65, 82, 2, (155, 169, 201), max_chars=18)
    _rect(pixels, 12, 105, 216, 66, (22, 31, 55))
    temperature = '--' if state.temperature_c == -128 else str(state.temperature_c)
    _text(pixels, f"{temperature}C {state.weather}", 20, 114, 2, (249, 197, 107), 16)
    _text(pixels, f"STEPS {state.steps}", 20, 141, 2, (181, 199, 255), 16)
    _text(pixels, f"HR {state.heart_rate}", 145, 114, 2, (255, 120, 147), 9)
    _text(pixels, f"BAT {state.battery}%", 145, 141, 2, (125, 226, 168), 9)
    _rect(pixels, 12, 184, 216, 43, (36, 52, 92))
    _text(pixels, "AI BRIEF", 20, 191, 2, (168, 184, 255), 12)
    _text(pixels, state.ai_message, 20, 211, 1, (245, 247, 255), 35)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as stream:
        stream.write(f"P6\n{WIDTH} {HEIGHT}\n255\n".encode("ascii"))
        for row in pixels:
            stream.write(bytes(channel for pixel in row for channel in pixel))


def fallback_state() -> FrameState:
    now = time.localtime()
    return FrameState(
        time_text=time.strftime("%H:%M", now),
        date=time.strftime("%a, %d %b", now),
        weather="Offline",
        temperature_c=0,
        steps=0,
        heart_rate=0,
        battery=0,
        ai_message="Backend unavailable; showing Python preview.",
    )


def run(args: argparse.Namespace) -> int:
    health_url, state_url = _urls(args.backend_url)
    print(f"[preview] Python framebuffer {WIDTH}x{HEIGHT}; no firmware or LVGL execution")
    try:
        health = _get_json(health_url)
        if not health.get("ok", False):
            raise RuntimeError("health endpoint returned ok=false")
        print(f"[backend] healthy service={health.get('service', 'unknown')}")
    except (OSError, ValueError, RuntimeError, urllib.error.URLError) as exc:
        if args.strict_backend:
            print(f"[backend] ERROR {exc}", file=sys.stderr)
            return 2
        print(f"[backend] unavailable ({exc}); using offline frame")

    last_state: Optional[FrameState] = None
    for index in range(args.frames):
        try:
            last_state = FrameState.from_payload(_get_json(state_url))
        except (OSError, ValueError, urllib.error.URLError) as exc:
            if args.strict_backend:
                print(f"[backend] state ERROR {exc}", file=sys.stderr)
                return 3
            last_state = fallback_state()
        assert last_state is not None
        render_frame(last_state, args.output)
        print(
            f"[frame {index + 1}/{args.frames}] {last_state.time_text} | "
            f"{last_state.temperature_c}C {last_state.weather} | "
            f"steps={last_state.steps} hr={last_state.heart_rate} battery={last_state.battery}%"
        )
        if index + 1 < args.frames and args.interval > 0:
            time.sleep(args.interval)
    print(f"HOST_PREVIEW_OK frames={args.frames} output={args.output}")
    return 0


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="AIWatch Python preview (not firmware emulation)")
    parser.add_argument("--backend-url", default="http://127.0.0.1:8080")
    parser.add_argument("--frames", type=int, default=3)
    parser.add_argument("--interval", type=float, default=0.25)
    parser.add_argument("--output", type=Path, default=Path("artifacts/qemu-frame.ppm"))
    parser.add_argument("--strict-backend", action="store_true")
    args = parser.parse_args(argv)
    if args.frames < 1:
        parser.error("--frames must be at least 1")
    return run(args)


if __name__ == "__main__":
    raise SystemExit(main())
