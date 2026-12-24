#!/usr/bin/env python3
"""Convert a binary PPM (P6) screenshot produced by QEMU screendump to PNG.

Usage: python ppm_to_png.py input.ppm [output.png]

Only handles 8-bit-per-channel raw RGB PPM, which is exactly what QEMU's
``screendump`` writes. No third-party dependencies.
"""

from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:2] != b"P6":
        raise ValueError("only binary PPM (P6) is supported")

    pos = 2
    values: list[int] = []
    while len(values) < 3:
        while data[pos] in b" \t\r\n":
            pos += 1
        if data[pos] == ord("#"):
            while data[pos] not in b"\r\n":
                pos += 1
            continue
        start = pos
        while data[pos] not in b" \t\r\n":
            pos += 1
        values.append(int(data[start:pos]))

    width, height, max_value = values
    if max_value != 255:
        raise ValueError(f"unsupported PPM max value: {max_value}")
    pos += 1  # single whitespace after maxval
    pixels = data[pos:pos + width * height * 3]
    expected = width * height * 3
    if len(pixels) != expected:
        raise ValueError(f"truncated pixel data: {len(pixels)} != {expected}")
    return width, height, pixels


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        body = kind + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    stride = width * 3
    filtered = b"".join(b"\x00" + rgb[y * stride:(y + 1) * stride] for y in range(height))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(filtered, 9))
    png += chunk(b"IEND", b"")
    path.write_bytes(png)


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix(".png")
    width, height, pixels = read_ppm(src)
    write_png(dst, width, height, pixels)
    print(f"{dst} ({width}x{height})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
