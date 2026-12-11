"""Brand the pinned S14 menu backdrop without distributing game artwork."""
from __future__ import annotations

import hashlib
import struct
from itertools import groupby

import mod_archive

ASSET_ARCHIVE_SHA256 = "6945dc862f2360df61ce9d21652a5587b4637b1251ae51d0d1e2ce1713588cd9"
EXPANSION_SHA256 = "04e35bffeae8d9959042832055702f8b5b4567ca5505ff1df0cf3fd6d5beb6c2"
SOURCE_MEMBER = r"data\global\ui\FrontEnd\gameselectscreenEXP.dc6"
PALETTE_MEMBER = r"data\global\palette\ACT5\pal.dat"
OUTPUT_PATH = SOURCE_MEMBER.replace("\\", "/")
SOURCE_SHA256 = "df032e8bc50650caa1d3275b847cddfcb2237da1098cee3770f9e72feca47f45"
PALETTE_SHA256 = "cfbf6536791a33303323e066fbcbf6fae17f66354829a9236877b1129becc0be"
RECORD = {"path": OUTPUT_PATH, "bytes": 483838,
          "sha256": "18de76eb185a0e43975034b3d7ad84f34047c3e5f4dff4391e15860328c6be3b"}
ARTWORK = "assets/abyss-title.dc6"
ARTWORK_RECORD = {"path": OUTPUT_PATH, "bytes": 488892,
                  "sha256": "3365b85309c6e315e2072a3b55b6cb70f8e3bbb60cd7da75d648353a729869ba"}

# Original glyph masks; no game fonts or backdrop pixels are included here.
GLYPHS = {
    "T": (127, 73, 8, 8, 8, 8, 8, 28),
    "H": (119, 34, 34, 62, 34, 34, 34, 119),
    "E": (127, 33, 36, 60, 36, 32, 33, 127),
    "A": (8, 20, 20, 34, 62, 65, 65, 99),
    "B": (124, 34, 34, 60, 34, 33, 33, 126),
    "Y": (119, 34, 20, 8, 8, 8, 8, 28),
    "S": (31, 33, 32, 28, 2, 1, 33, 62),
}


def _wordmark() -> set[tuple[int, int]]:
    ink = set()
    x = 313
    for letter in "THE ABYSS":
        if letter == " ":
            x += 14
            continue
        for row, bits in enumerate(GLYPHS[letter]):
            for col in range(7):
                if bits & (64 >> col):
                    ink.update((x + col * 2 + dx, 196 + row * 3 + dy)
                               for dx in range(2) for dy in range(3))
        x += 20
    return ink


def _design(palette: bytes) -> dict[tuple[int, int], int]:
    colors = [tuple(palette[i:i+3][::-1]) for i in range(0, 768, 3)]

    def match(rgb):
        return min(range(1, 256), key=lambda i: sum((a-b)**2 for a, b in zip(colors[i], rgb)))

    dark, inset, rule, shade, light = map(match, (
        (15, 14, 13), (23, 19, 17), (101, 77, 50), (122, 91, 55), (234, 210, 161)))
    design = {}
    # Chamfered panel masks the original wording below the separate animated logo.
    for y in range(181, 234):
        bevel = max(0, 4 - min(y - 181, 233 - y))
        for x in range(294 + bevel, 506 - bevel):
            edge = min(y - 181, 233 - y, x - 294 - bevel, 505 - bevel - x)
            design[x, y] = rule if edge == 0 else dark if edge < 4 else inset
    ink = _wordmark()
    design.update({(x + 1, y + 1): shade for x, y in ink})
    design.update({p: light for p in ink})
    return design


def brand(source: bytes, palette: bytes) -> bytes:
    """Replace the subtitle while preserving every other pixel and DC6 frame."""
    if (hashlib.sha256(source).hexdigest() != SOURCE_SHA256 or
            hashlib.sha256(palette).hexdigest() != PALETTE_SHA256):
        raise ValueError("Unauthenticated S14 menu backdrop or ACT5 palette")
    data = bytearray(source)
    design = _design(palette)
    # The panel is entirely in the second tile of the first row.
    offsets = struct.unpack_from("<12I", data, 24)
    frame = offsets[1]
    flip, width, height, *_, length = struct.unpack_from("<8I", data, frame)
    if (flip, width, height) != (0, 256, 256):
        raise ValueError("Unexpected menu tile layout")
    start = frame + 32
    cursor = start
    rows = []
    for y in range(255, -1, -1):
        row_start = cursor
        row = [None] * width
        x = 0
        while (op := data[cursor]) != 128:
            cursor += 1
            if op > 128:
                x += op - 128
            else:
                row[x:x + op] = data[cursor:cursor + op]
                x += op
                cursor += op
        cursor += 1
        if not 181 <= y < 234:
            rows.append(data[row_start:cursor])
            continue
        for col in range(width):
            row[col] = design.get((col + 256, y), row[col])
        encoded = bytearray()
        for transparent, group in groupby(row, key=lambda value: value is None):
            run = list(group)
            for offset in range(0, len(run), 127):
                chunk = run[offset:offset + 127]
                encoded.append(len(chunk) + (128 if transparent else 0))
                if not transparent:
                    encoded.extend(chunk)
        encoded.append(128)
        rows.append(encoded)
    if cursor != start + length:
        raise ValueError("Unexpected menu tile row count")
    payload = b"".join(rows)
    delta = len(payload) - length
    data[start:cursor] = payload
    struct.pack_into("<I", data, frame + 28, len(payload))
    for i, offset in enumerate(offsets):
        position = offset + (delta if i > 1 else 0)
        struct.pack_into("<I", data, 24 + 4 * i, position)
        if i > 0:
            next_frame = struct.unpack_from("<I", data, position + 24)[0]
            struct.pack_into("<I", data, position + 24, next_frame + delta)
    return bytes(data)


def from_archives(assets, expansion) -> bytes:
    with mod_archive._authenticated_archive(assets, ASSET_ARCHIVE_SHA256) as read:
        source = read(SOURCE_MEMBER)
    with mod_archive._authenticated_archive(expansion, EXPANSION_SHA256) as read:
        return brand(source, read(PALETTE_MEMBER))
