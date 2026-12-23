#pragma once
#include <cstdint>

namespace RoguelikeInvaders {
// S14 Patch 2 MonStats.hcIdx and MonAI row, in server player class order.
struct StockClass { int id, ai; };
inline constexpr StockClass nemeses[] = {
    {1183, 59}, // Amazon: BloodRaven
    {1189, 53}, // Sorceress: Summoner
    {1187, 53}, // Necromancer: Summoner
    {1188, 44}, // Paladin: Duriel
    {1185, 44}, // Barbarian: Duriel
    {1186, 53}, // Druid: Summoner
    {1184, 44}, // Assassin: Duriel
};
// Only Act II uses an existing hostile hireling. Never repurpose a follower.
struct Company {
    StockClass monster;
    const wchar_t* name;
    const char *exceptional, *elite;
    int skills[4];
};
// Use compiled S14 row ordinals, not the discontinuous source hcIdx column.
inline constexpr Company companies[] = {
    {{1283, 35},  L"Rogues",        "8l8", "6l7", {339, 340, 342}},
    {{893, 47},   L"Desert Guards", "9sr", "7sr", {467, 468, 465, 466}},
    {{1284, 28},  L"Iron Wolves",   "9ls", "7ls", {462, 461}},
    {{1285, 28},  L"Ascendants",    "9bw", "7bw", {84, 67}},
    {{1286, 125}, L"Barbarians",    "9bs", "7bs", {328}},
};
constexpr const Company* CompanyFor(int id) {
    for (const auto& company : companies)
        if (id == company.monster.id) return &company;
    return nullptr;
}
constexpr int SquadSize(int depth) {
    return depth < 80 ? 0 : depth >= 170 ? 10 : 1 + (depth - 80) / 10;
}
// Rank and equipment never depend on how many enemies rolled or survived.
constexpr int SkillRank(int depth) {
    return depth < 80 ? 0 : depth >= 200 ? 40 : 10 + (depth - 80) / 4;
}

// S14 Weapons/Armor exceptional and elite upgrades of the Invader MonStats2
// components. The dual-wield artwork isn't permission to equip two weapons:
// D2Common +1F980 restricts monster pairs to a separate class whitelist.
struct HeroPiece { const char* code; std::uint8_t slot; };
struct HeroKit {
    int level, quality;
    HeroPiece pieces[6];
};
constexpr bool IsHero(int monster) {
    return monster >= 1183 && monster <= 1189;
}
constexpr HeroKit HeroGear(int monster, int depth) {
    if (depth <= 50 || !IsHero(monster)) return {};
    struct Bases { const char *weapon, *shield, *helm; };
    constexpr Bases kits[][2] = {
        {{"am6", nullptr, "ci1"}, {"amb", nullptr, "ci3"}}, // Amazon bow
        {{"9lw", nullptr, "xhm"}, {"7lw", nullptr, "uhm"}}, // Assassin claws
        {{"9bs", nullptr, "baa"}, {"7bs", nullptr, "baf"}}, // Barbarian sword
        {{"9cl", "xsh", "dr8"}, {"7cl", "ush", "drd"}},     // Druid club + pelt
        {{"9bw", "ne7", "xsk"}, {"7bw", "neg", "usk"}},     // Necromancer wand + head
        {{"9fl", "pa8", "xrn"}, {"7fl", "pad", "urn"}},     // Paladin flail + shield
        {{"8cs", nullptr, "xsk"}, {"6cs", nullptr, "usk"}}, // Sorceress staff
    };
    const bool elite = depth >= 90;
    const auto& bases = kits[monster - 1183][elite];
    return {depth < 99 ? depth : 99, depth < 70 ? 4 : 6, {
        {bases.weapon, 4}, {bases.shield, 5}, {bases.helm, 1},
        {elite ? "utp" : "xtp", 3}, {depth >= 110 ? "uhg" : nullptr, 10},
        {depth >= 130 ? "uhb" : nullptr, 9},
    }};
}

constexpr HeroKit HireGear(const Company& company, int depth) {
    if (depth < 80) return {};
    const bool elite = depth >= 100;
    return {depth < 99 ? depth : 99, depth < 90 ? 4 : 6, {
        {elite ? company.elite : company.exceptional, 4},
        {elite ? "uhm" : "xhm", 1}, {elite ? "utp" : "xtp", 3},
        {depth >= 120 ? "uhg" : nullptr, 10},
        {depth >= 140 ? "uhb" : nullptr, 9},
        {depth >= 160 ? "uhc" : nullptr, 8},
    }};
}

constexpr bool NecromancerMinion(int leader, unsigned child) {
    return leader == 1187 && (child == 1190 || child == 1191);
}

constexpr int FirstBP(int depth) {
    if (depth <= 50) return 0;
    if (depth <= 60) return (depth - 50) * 100;
    return depth < 100 ? 1000 + (depth - 60) * 225 : 10000;
}
constexpr int SecondBP(int depth) {
    return depth < 100 ? 0 : depth < 139 ? (depth - 99) * 25 : 1000;
}

// Use only saved zone inputs, never the transient unit ID or game RNG.
constexpr std::uint32_t Mix(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
struct Plan {
    StockClass nemesis, secondNemesis;
    int hunters, mercenaries;
    const Company* company;
};
constexpr Plan Roll(int depth, unsigned playerClass, int area, int monster, int density) {
    if (depth <= 50 || playerClass >= sizeof(nemeses) / sizeof(*nemeses)) return {};
    const auto seed = Mix(depth) ^ Mix((unsigned(area) << 16) | unsigned(monster)) ^
        Mix(unsigned(density) + 0x9e3779b9u);
    const int first = Mix(seed) % 10000;
    const int second = Mix(seed ^ 0x85ebca6bu) % 10000;
    const bool squad = depth >= 80 && Mix(seed ^ 0xc2b2ae35u) % 10000 < 1000;
    const bool two = second < SecondBP(depth);
    const auto other = two ? nemeses[Mix(seed ^ 0x27d4eb2du) %
        (sizeof(nemeses) / sizeof(*nemeses))] : StockClass{};
    const auto* company = squad ? &companies[Mix(seed ^ 0xa597bc71u) % 5] : nullptr;
    return {nemeses[playerClass], other, (first < FirstBP(depth)) + two,
        squad ? SquadSize(depth) : 0, company};
}
}
