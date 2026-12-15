#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace RoguelikeSummitGeometry {
// Authenticated S14 RogC-arreattop.ds1 SHA-256:
// 91eedffda304689985bdabf6b9dad9a0373b142330b32fd267db4ec4bc73acb8.
// Floor 0's circular style-0x15 mosaic spans tile cells [6,14) x [12,20).
// Its actual center is tile boundary (10,16), not the DS1 midpoint (10,14).
// One DS1 tile is five game subtiles; the nearby floor frame is style 0x14.
// The loaded S14 LvlPrest File1 is an absolute-in-archive Windows path,
// unlike the relative forward-slash value authored in lvlprest.txt.
constexpr bool CompiledSummitPreset(std::string_view file) noexcept {
    return file == "DATA\\GLOBAL\\TILES\\Expansion\\mountaintop\\RogC-arreattop.ds1";
}

constexpr std::string_view kFortressPath = "DATA\\GLOBAL\\TILES\\Act4\\Fort\\Fortress.ds1";
constexpr int kFortressWidth = 32, kFortressHeight = 24;
constexpr int kWidthTiles = 20;
constexpr int kHeightTiles = 28;
constexpr int kSubtilesPerTile = 5;
constexpr int kCircleX = 10 * kSubtilesPerTile;
constexpr int kCircleY = 16 * kSubtilesPerTile;

struct Tile { int x, y; };

// Installed S14 town presets. Lut Gholein normally lets its outdoor
// generator select an entrance; use the west variant (File2) explicitly.
struct EventPreset {
    unsigned level, width, height, type, mask, fileIndex;
    std::string_view path;
    Tile plaza;
    unsigned module = 0; // A maze piece has a Def but no LevelId of its own.
};
inline constexpr std::array<EventPreset, 5> kTowns{{
    {1, 56, 40, 1, 1983, 0, "DATA\\GLOBAL\\TILES\\Act1\\Town\\TownN1.ds1", {140, 55}},
    {40, 56, 56, 12, 8191, 1, "DATA\\GLOBAL\\TILES\\Act2\\Town\\LutW.ds1", {100, 142}},
    {75, 64, 48, 20, 1023, 0, "DATA\\GLOBAL\\TILES\\Act3\\Docktown\\DockTown3.ds1", {225, 110}},
    {103, kFortressWidth, kFortressHeight, 26, 127, 0, kFortressPath, {90, 30}},
    {109, 40, 40, 29, 1048575, 0, "DATA\\GLOBAL\\TILES\\Expansion\\Town\\townWest.ds1", {87, 128}},
}};

inline constexpr EventPreset kBarracks{28, 10, 14, 7, 75, 0,
    "DATA\\GLOBAL\\TILES\\Act1\\Barracks\\BarWForge.ds1", {21, 42}, 202};
inline constexpr EventPreset kPalace{50, 16, 19, 14, 79, 0,
    "DATA\\GLOBAL\\TILES\\Act2\\Palace\\Harem2.ds1", {64, 48}};
inline constexpr EventPreset kCourtyard{81, 16, 16, 22, 4095, 0,
    "DATA\\GLOBAL\\TILES\\Act3\\Kurast\\MetroTemple2.ds1", {51, 51}, 647};
constexpr EventPreset At(EventPreset preset, Tile plaza) noexcept {
    preset.plaza = plaza;
    return preset;
}
inline constexpr EventPreset kSmithy = At(kTowns[4], {137, 64});
inline constexpr EventPreset kImbueHall = At(kTowns[3], {90, 45});
inline constexpr EventPreset kVaught{124, 84, 84, 32, 1, 0,
    "DATA\\GLOBAL\\TILES\\Expansion\\wildtemple\\NihlE.ds1", {37, 211}};

// These shipped DS1s each have a different footprint. Their centers are in
// *game subtiles*, chosen on walkable floor with room for the three exits and
// rigid event shapes. A level of the same size but a different preset is not
// an encounter map. The live planner still checks room ownership and collision.
struct TinyPreset {
    std::string_view path;
    int width, height;
    Tile landing;
};
inline constexpr std::array<TinyPreset, 3> kTinyPresets{{
    {"DATA\\GLOBAL\\TILES\\Act1\\Barracks\\RogC-barracks.ds1", 10, 14, {18, 42}},
    {"DATA\\GLOBAL\\TILES\\Act1\\Catacomb\\RogC-catacomb.ds1", 12, 12, {35, 30}},
    {"DATA\\GLOBAL\\TILES\\Act2\\Maggot\\RogC-queen.ds1", 10, 10, {20, 25}},
}};
constexpr const TinyPreset* TinyPresetForSize(int width, int height) noexcept {
    for (const auto& preset : kTinyPresets)
        if (width == preset.width && height == preset.height) return &preset;
    return nullptr;
}
constexpr bool CompiledTinyEncounterPreset(std::string_view file, int width, int height) noexcept {
    const auto* preset = TinyPresetForSize(width, height);
    return preset && file == preset->path;
}

constexpr bool Same(Tile a, Tile b) noexcept {
    return a.x == b.x && a.y == b.y;
}
constexpr bool WorldCenter(int levelX, int levelY, int levelWidth,
    int levelHeight, Tile& center, const EventPreset* event = nullptr) noexcept {
    if (levelX < 0 || levelY < 0) return false;
    Tile offset{kCircleX, kCircleY};
    if (event) {
        if (levelWidth != int(event->width) || levelHeight != int(event->height)) return false;
        offset = event->plaza;
    } else if (levelWidth == kFortressWidth && levelHeight == kFortressHeight) {
        // The open hall between the two eastern stairheads.
        offset = {90, 45};
    } else if (levelWidth != kWidthTiles || levelHeight != kHeightTiles) {
        const auto* preset = TinyPresetForSize(levelWidth, levelHeight);
        if (!preset) return false;
        offset = preset->landing;
    }
    const int64_t x = int64_t(levelX) * kSubtilesPerTile + offset.x;
    const int64_t y = int64_t(levelY) * kSubtilesPerTile + offset.y;
    if (x > UINT16_MAX || y > UINT16_MAX) return false;
    center = {static_cast<int>(x), static_cast<int>(y)};
    return true;
}
constexpr bool Center(int levelX, int levelY, int levelWidth, int levelHeight,
    int roomX, int roomY, int roomWidth, int roomHeight, Tile& center,
    const EventPreset* event = nullptr) noexcept {
    Tile mapped{};
    if (!WorldCenter(levelX, levelY, levelWidth, levelHeight, mapped, event) ||
        roomWidth <= 0 || roomHeight <= 0 ||
        roomX < levelX || roomY < levelY ||
        int64_t(roomX) + roomWidth > int64_t(levelX) + levelWidth ||
        int64_t(roomY) + roomHeight > int64_t(levelY) + levelHeight ||
        mapped.x / kSubtilesPerTile < roomX ||
        mapped.x / kSubtilesPerTile >= int64_t(roomX) + roomWidth ||
        mapped.y / kSubtilesPerTile < roomY ||
        mapped.y / kSubtilesPerTile >= int64_t(roomY) + roomHeight)
        return false;
    center = mapped;
    return true;
}
// Isometric projection: screen X tracks (game X - game Y), screen Y their sum.
// These give left/top, right/top, bottom tomes around the center.
constexpr std::array<Tile, 3> kTomeOffsets{{{-8, 1}, {1, -8}, {9, 9}}};
constexpr std::array<Tile, 3> Triangle(Tile center) noexcept {
    return {{{center.x + kTomeOffsets[0].x, center.y + kTomeOffsets[0].y},
        {center.x + kTomeOffsets[1].x, center.y + kTomeOffsets[1].y},
        {center.x + kTomeOffsets[2].x, center.y + kTomeOffsets[2].y}}};
}
// Two aligned columns, with the weapon racks above the armor stands.
constexpr unsigned kArmoryRackCount = 4;
constexpr bool WeaponRack(unsigned index) noexcept { return index < kArmoryRackCount / 2; }
constexpr Tile ArmoryRackOffset(unsigned index, int step) noexcept {
    const int column = int(index % 2) * step - step / 2;
    const int row = WeaponRack(index) ? -step : step;
    return {row + column, row - column};
}
// Clockwise from twelve o'clock. A subtile projects to (2*(x-y), x+y),
// so a regular pentagon on screen needs asymmetric world offsets.
using ContainerRing = std::array<Tile, 5>;
inline constexpr std::array<ContainerRing, 2> kContainerRings{{
    {{{-8,-8}, {2,-6}, {9,4}, {4,9}, {-6,2}}},
    {{{-6,-6}, {1,-5}, {7,3}, {3,7}, {-5,1}}},
}};
constexpr std::array<Tile, 3> PortalTriangle(Tile center, const EventPreset* preset = nullptr) noexcept {
    // Keep exits outside the displays: left of the palace arcade, below
    // the racks and urns in the two wider chambers.
    if (preset == &kPalace)
        return {{{center.x - 16, center.y + 12}, {center.x - 12, center.y + 10},
                 {center.x - 8, center.y + 8}}};
    if (preset == &kSmithy || preset == &kVaught)
        return {{{center.x + 6, center.y + 14}, {center.x + 10, center.y + 10},
                 {center.x + 14, center.y + 6}}};
    auto vertices = Triangle(center);
    for (auto& tile : vertices)
        tile = {center.x - (tile.x - center.x), center.y - (tile.y - center.y)};
    return vertices;
}

} // namespace RoguelikeSummitGeometry
