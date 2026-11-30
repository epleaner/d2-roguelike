"""Derive authenticated Tome and Town Portal Scroll inventory sprites.

Only palette indices in opaque DC6 runs change; headers, geometry, transparency,
frame ordering and run encoding remain byte-for-byte identical.
"""
from __future__ import annotations

import hashlib
import struct

SOURCE_MEMBER = r"data\global\items\invbbk.dc6"
PALETTE_MEMBER = r"data\global\palette\units\pal.dat"
OUTPUT_PATH = "data/global/items/invrmt.dc6"
SOURCE_SHA256 = "d01dd979e74e70ecb76c7335e64ba2347eb6f96e064279755146c7b1c6da00da"
PALETTE_SHA256 = "03bad2cfac7b2549c901d0d3f9d2b2f7a692b3e220b1a6a595ca93e51f6217ef"
OUTPUT_SHA256 = "4f31c9596c09d561b6940765fc419f5d964571feb8f0a2d5e6c8a67040d36be4"
OUTPUT_BYTES = 1387
SCROLL_SOURCE_MEMBER = r"data\global\items\invbsc.dc6"
SCROLL_OUTPUT_PATH = "data/global/items/invfgs.dc6"
SCROLL_SOURCE_SHA256 = "e2d62d66cf4a873d2d15d7bba25544a95c60a156b3b8fae03b32c77fd91b2da7"
SCROLL_OUTPUT_SHA256 = "a2f53e4715b695aecd4445e5e20f8c741111b09512fb12593b74babe1a88cfa1"
SCROLL_OUTPUT_BYTES = 405


def recolor(source: bytes, palette: bytes) -> bytes:
    """Map the pinned portal book's pixels to dark, neutral palette entries."""
    return _recolor(source, palette, SOURCE_SHA256, OUTPUT_SHA256, OUTPUT_BYTES, 56, "Tome")


def recolor_scroll(source: bytes, palette: bytes) -> bytes:
    """Map the pinned Town Portal Scroll's pixels to the same neutral palette."""
    return _recolor(source, palette, SCROLL_SOURCE_SHA256, SCROLL_OUTPUT_SHA256,
                    SCROLL_OUTPUT_BYTES, 28, "Scroll")


def _recolor(source, palette, source_sha256, output_sha256, output_bytes, frame_height, label):
    if (len(source) != output_bytes or hashlib.sha256(source).hexdigest() != source_sha256 or
            len(palette) != 768 or hashlib.sha256(palette).hexdigest() != PALETTE_SHA256):
        raise ValueError(f"{label} source sprite or palette differs from the authenticated asset")
    data = bytearray(source)
    u32 = lambda offset: struct.unpack_from("<I", data, offset)[0]
    if (u32(0), u32(16), u32(20), u32(24)) != (6, 1, 1, 28):
        raise ValueError(f"Unexpected {label} DC6 header")
    frame = u32(24)
    width, height = u32(frame + 4), u32(frame + 8)
    if (width, height) != (28, frame_height):
        raise ValueError(f"Unexpected {label} frame dimensions")
    cursor = frame + 32
    end = cursor + u32(frame + 28)
    if end > len(data):
        raise ValueError(f"Truncated {label} frame")
    colors = [(palette[index + 2], palette[index + 1], palette[index])
              for index in range(0, len(palette), 3)]
    neutral = [(index, color) for index, color in enumerate(colors)
               if index and max(color) - min(color) <= 6]
    if not neutral:
        raise ValueError(f"{label} palette lacks neutral colors")
    mapping = []
    for r, g, b in colors:
        target = (85 * (2126 * r + 7152 * g + 722 * b) + 500000) // 1000000
        mapping.append(min(neutral, key=lambda candidate: sum(
            (channel - target) ** 2 for channel in candidate[1]))[0])
    row = x = 0
    while cursor < end:
        opcode = data[cursor]
        cursor += 1
        if opcode == 128:
            row += 1
            x = 0
            if row > height:
                raise ValueError(f"Invalid {label} row count")
        elif opcode > 128:
            x += opcode - 128
            if row >= height or x > width:
                raise ValueError(f"Invalid {label} transparent run")
        else:
            if row >= height or x + opcode > width or cursor + opcode > end:
                raise ValueError(f"Invalid {label} color run")
            for position in range(cursor, cursor + opcode):
                data[position] = mapping[data[position]]
            cursor += opcode
            x += opcode
    if row != height or hashlib.sha256(data).hexdigest() != output_sha256:
        raise ValueError(f"Derived {label} sprite differs from the pinned output")
    return bytes(data)
