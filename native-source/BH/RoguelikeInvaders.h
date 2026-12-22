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
// act2hireTraitorBoss: the hostile GU with TraitorBossConeJab and
// TraitorBossStunSpear, not the aligned act2hire (338, Hireable).
inline constexpr StockClass traitor{893, 47};
constexpr bool NecromancerMinion(int leader, unsigned child) {
    return leader == 1187 && (child == 1190 || child == 1191);
}

constexpr int FirstBP(int depth) {
    if (depth <= 50) return 0;
    if (depth <= 100) return (depth - 50) * 100;
    return depth < 120 ? 5000 + (depth - 100) * 250 : 10000;
}
constexpr int SecondBP(int depth) {
    return depth <= 120 ? 0 : depth < 160 ? (depth - 120) * 25 : 1000;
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
    StockClass nemesis;
    int hunters, mercenaries;
};
constexpr Plan Roll(int depth, unsigned playerClass, int area, int monster, int density) {
    if (depth <= 50 || playerClass >= sizeof(nemeses) / sizeof(*nemeses)) return {};
    const auto seed = Mix(depth) ^ Mix((unsigned(area) << 16) | unsigned(monster)) ^
        Mix(unsigned(density) + 0x9e3779b9u);
    const int first = Mix(seed) % 10000;
    const int second = Mix(seed ^ 0x85ebca6bu) % 10000;
    const bool squad = depth >= 80 && Mix(seed ^ 0xc2b2ae35u) % 10000 < 1000;
    return {nemeses[playerClass], (first < FirstBP(depth)) + (second < SecondBP(depth)),
        squad ? 2 : 0};
}
}
