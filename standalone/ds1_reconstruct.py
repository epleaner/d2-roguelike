"""Rebuild pinned S14 DS1 edits from authenticated, player-owned source bytes.

The bounded v17/v18 layout follows DS1 Studio's MIT-licensed parser at
https://github.com/RoofooEvazan/ds1-studio/tree/d935da9082028ed2aa7d7fbf50185f723343b535

MIT License
Copyright (c) 2026 RoofooEvazan

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
"""
from __future__ import annotations

import struct

_I32 = struct.Struct("<i")
_EMPTY = b"\x00" * 4
_TOWN_OBJECTS = frozenset((52, 102, 110, 417))


def _layout(source: bytes):
    """Find semantic sections, rejecting unsupported or ambiguous DS1 layouts."""
    pos = 0

    def number():
        nonlocal pos
        if pos + 4 > len(source):
            raise ValueError("Truncated authenticated DS1")
        value = _I32.unpack_from(source, pos)[0]
        pos += 4
        return value

    version, width, height = number(), number() + 1, number() + 1
    if version not in (17, 18) or not 1 <= width <= 256 or not 1 <= height <= 256:
        raise ValueError("Unsupported authenticated DS1 header")
    cells = width * height
    number()  # Act (preserved)
    has_groups = number() in (1, 2)
    file_count = number()
    if not 0 <= file_count <= 128:
        raise ValueError("Invalid authenticated DS1 file list")
    for _ in range(file_count):
        end = source.find(b"\x00", pos)
        if end < pos or end - pos > 1024:
            raise ValueError("Invalid authenticated DS1 file name")
        pos = end + 1
    walls, floors = number(), number()
    if not 0 <= walls <= 4 or not 0 <= floors <= 2:
        raise ValueError("Invalid authenticated DS1 layers")
    wall_offsets = []
    for _ in range(walls):
        wall_offsets.append((pos, pos + cells * 4))
        pos += cells * 8
    pos += (floors + 1 + has_groups) * cells * 4
    if pos + 4 > len(source):
        raise ValueError("Truncated authenticated DS1 cells")
    count_offset = pos
    count = number()
    if not 0 <= count <= 4096 or pos + count * 20 > len(source):
        raise ValueError("Invalid authenticated DS1 object count")
    objects = []
    for _ in range(count):
        objects.append((_I32.unpack_from(source, pos)[0],
                        _I32.unpack_from(source, pos + 4)[0],
                        _I32.unpack_from(source, pos + 8)[0],
                        _I32.unpack_from(source, pos + 12)[0], pos))
        pos += 20
    end_objects = pos
    if has_groups:
        if version == 18:
            number()  # Groups header
        groups = number()
        if not 0 <= groups <= 4096 or pos + groups * 20 > len(source):
            raise ValueError("Invalid authenticated DS1 groups")
        pos += groups * 20
    path_count_offset = pos
    paths = number()
    if not 0 <= paths <= 4096:
        raise ValueError("Invalid authenticated DS1 path count")
    path_owners = []
    for _ in range(paths):
        points, x, y = number(), number(), number()
        if not 0 <= points <= 4096 or pos + points * 12 > len(source):
            raise ValueError("Invalid authenticated DS1 NPC path")
        path_owners.append((x, y))
        pos += points * 12
    if pos != len(source):
        raise ValueError("Unexpected authenticated DS1 trailing bytes")
    return width, height, wall_offsets, count_offset, objects, end_objects, path_count_offset, path_owners


def seal_town(source: bytes) -> bytes:
    """Mark the outside two tile rows as impassable without changing artwork."""
    width, height, walls, count_offset, *_ = _layout(source)
    if (width, height, len(walls)) != (57, 41, 2):
        raise ValueError("Unsupported town collision layout")
    cells = width * height
    floor = walls[-1][1] + cells * 4
    if count_offset != floor + 2 * cells * 4:
        raise ValueError("Unsupported town floor layers")
    output = bytearray(source)
    for y in range(height - 1):
        for x in range(width - 1):
            if 2 <= x < width - 3 and 2 <= y < height - 3:
                continue
            offset = floor + (y * width + x) * 4
            value = struct.unpack_from("<I", source, offset)[0]
            if not value:
                raise ValueError("Town boundary has an empty floor cell")
            struct.pack_into("<I", output, offset, value | 0x20000)
    return bytes(output)


def _harem_gallery(output, width, height, walls, count_offset):
    """Keep the palace's three chambers, using its own wall ends and paving."""
    cells = width * height
    if (width, height, len(walls)) != (17, 20, 2) or count_offset != walls[-1][1] + 12 * cells:
        raise ValueError("Unsupported Harem collision layout")
    floor = walls[-1][1] + 4 * cells

    def place(layers, x, y, source=None):
        index = 4 * (y * width + x)
        for layer in layers:
            value = _EMPTY
            if source is not None:
                start = layer + 4 * (source[1] * width + source[0])
                value = output[start:start + 4]
            output[layer + index:layer + index + 4] = value

    # Tile the two stairwells and close the detached Lut Gholein entrance.
    # The old warp-only edit left the collision and art of all three exits.
    for y in (2, 3, 16, 17):
        for x in (8, 9):
            place((floor,), x, y, (14 + x % 2, 8 + y % 2))
    for y in range(6, 11):
        for x in (0, 1):
            place((*walls[0], floor), x, y)
        if y >= 7:
            place(walls[0], 2, y, (2, 12))
        if y >= 8:
            place((floor,), 2, y, (14, 8 + y % 2))

    # The campaign arches have just three open subtiles. End the walls
    # either side of a two-tile passage instead, including for large units.
    for y in (6, 13):
        place(walls[0], 6, y, (16, 13))
        place(walls[0], 7, y)
        place(walls[0], 8, y)
        place(walls[0], 9, y, (2, 13))

    # Keep the outer wall inside the playable 16x19 grid, not on the DS1
    # seam. FillBlanks supplies blocking terrain beneath the moved wall.
    for y in range(6, 14):
        place(walls[0], 15, y, (16, y))
        place(walls[0], 16, y)
        place((floor,), 15, y)
    for x in range(4, 13):
        place(walls[0], x, 18, (x, 19))
        place(walls[0], x, 19)
        place((floor,), x, 18)


def reconstruct(source: bytes, operation: str, wall_cells: list[list[int]]) -> bytes:
    """Apply the selected semantic map edit, never binary deltas."""
    if operation == "copy":
        if wall_cells:
            raise ValueError("Copied DS1 cannot have edits")
        return source
    (width, height, wall_offsets, count_offset, objects, end_objects,
     path_count_offset, path_owners) = _layout(source)
    if operation in ("clear", "harem"):
        kept = []
    elif operation == "town":
        kept = [row for row in objects if row[0] != 1 and
                not (row[0] == 2 and row[1] in _TOWN_OBJECTS)]
    else:
        raise ValueError("Unsupported DS1 semantic edit")
    if path_owners:
        kept_offsets = {row[4] for row in kept}
        kept_positions = {(row[2], row[3]) for row in kept}
        removed_positions = {(row[2], row[3]) for row in objects if row[4] not in kept_offsets}
        if any(owner not in removed_positions or owner in kept_positions for owner in path_owners):
            raise ValueError("Authenticated DS1 has a surviving or orphan NPC path")
    output = bytearray(source[:count_offset])
    output += _I32.pack(len(kept))
    for row in kept:
        output += source[row[4]:row[4] + 20]
    output += source[end_objects:path_count_offset]
    output += _I32.pack(0)
    if len(wall_cells) != len({tuple(cell) for cell in wall_cells}):
        raise ValueError("Duplicate DS1 wall cell edit")
    for layer, x, y in wall_cells:
        if not 0 <= layer < len(wall_offsets) or not 0 <= x < width or not 0 <= y < height:
            raise ValueError("DS1 wall edit is outside the authenticated layout")
        tile, orientation = wall_offsets[layer]
        index = (y * width + x) * 4
        if (source[tile + index:tile + index + 4] == _EMPTY or
                source[orientation + index] not in (10, 11)):
            raise ValueError("Authenticated DS1 wall marker differs")
        output[tile + index:tile + index + 4] = _EMPTY
        output[orientation + index:orientation + index + 4] = _EMPTY
    if operation == "harem":
        _harem_gallery(output, width, height, wall_offsets, count_offset)
    return bytes(output)
