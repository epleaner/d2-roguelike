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
struct HeroPiece {
    const char* code;
    std::uint8_t slot;
    int row = -1;
    const char* name = nullptr;
    unsigned sockets = 0;
    constexpr int Quality(int ordinary) const { return sockets ? 2 : name ? 7 : ordinary; }
};
// Each company owns consecutive hostile variants, never a follower or map boss.
struct Company {
    StockClass monster;
    const wchar_t* name;
    const char* elite;
    int variants;
    HeroPiece unique, word;
};
// Compiled S14 ordinals, not the discontinuous source hcIdx column. Both
// casters use wands for their rare mastery suffixes. Mist avoids reanimation.
inline constexpr Company companies[] = {
    {{1283, 35}, L"Rogues", "6l7", 3,
        {"6lw", 4, 266, "Windforce"}, {"6lw", 4, 114, "Mist", 5}},
    {{1286, 36}, L"Desert Guards", "7sr", 3,
        {"7sr", 4, 382, "Arioc's Needle"}, {"7sr", 4, 101, "Infinity", 4}},
    {{1289, 28}, L"Iron Wolves", "7bw", 3,
        {"obc", 4, 367, "Eschuta's temper"}, {"6ws", 4, 181, "Phoenix", 4}},
    {{1292, 28}, L"Ascendants", "7bw", 2,
        {"7bw", 4, 351, "Boneshade"}, {"6ws", 4, 62, "Obsession", 6}},
    {{1294, 36}, L"Barbarians", "7bs", 2,
        {"7gd", 4, 261, "The Grandfather"}, {"7gd", 4, 26, "Breath of the Dying", 6}},
};
constexpr const Company* CompanyFor(int id) {
    for (const auto& company : companies)
        if (id >= company.monster.id && id < company.monster.id + company.variants) return &company;
    return nullptr;
}
struct HireSkills { int aura, skills[6]; };
inline constexpr HireSkills hireSkills[] = {
    {115, {385, 16, 13, 29}}, {120, {386, 31, 13, 29}}, {0, {545, 26, 17, 13, 29}},
    {103, {10}}, {104, {10}}, {108, {10}},
    {109, {462, 461, 456}}, {99, {464, 463, 457}}, {118, {460, 459, 458}},
    {0, {84, 552, 68, 67, 551, 374}}, {119, {101, 121, 371, 551}},
    {98, {144, 126}}, {0, {149, 146, 425}},
};
constexpr const HireSkills* SkillsFor(int id) {
    return CompanyFor(id) ? &hireSkills[id - companies[0].monster.id] : nullptr;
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
struct HeroKit {
    int level, quality;
    HeroPiece pieces[7]; // Optional shield for one-handed twins.
};
constexpr bool IsHero(int monster) {
    return monster >= 1183 && monster <= 1189;
}
constexpr bool FireCaster(int monster) { return monster == 1289 || monster == 1186; }
constexpr bool Caster(int monster) {
    return (monster >= 1289 && monster <= 1293) || monster == 1186 || monster == 1187 || monster == 1189;
}

// Both kinds of invader use the same promotion schedule. Preserve a hero's
// existing rare unlock at 70, before hostile hirelings can appear.
constexpr HeroKit Outfit(int monster, int depth, const char* weapon,
    HeroPiece unique, HeroPiece word) {
    const bool fire = FireCaster(monster);
    const bool caster = Caster(monster);
    HeroKit kit{depth < 99 ? depth : 99, depth < (IsHero(monster) ? 70 : 90) ? 4 : 6, {
        {weapon, 4}, {"uhm", 1}, {"utp", 3}, {"uhg", 10}, {"uhb", 9}, {"uhc", 8},
    }};
    auto& pieces = kit.pieces;
    if (depth >= 110) pieces[0] = unique;
    if (depth >= 115) {
        pieces[1] = caster ? HeroPiece{"uap", 1, 248, "Harlequin Crest"}
                           : HeroPiece{"usk", 1, 345, "Andariel's Visage"};
        pieces[2] = fire ? HeroPiece{"uui", 3, 358, "Ormus' Robes"}
                         : HeroPiece{"upl", 3, 251, "Arkaine's Valor"};
    }
    if (depth >= 120) {
        pieces[3] = caster ? HeroPiece{"utg", 10, 424, "Occultist"}
                           : HeroPiece{"uhg", 10, 391, "Steelrend"};
        pieces[4] = {"uvb", 9, 369, "Sandstorm Trek"};
        pieces[5] = caster ? HeroPiece{"ulc", 8, 373, "Arachnid Mesh"}
                           : HeroPiece{"uvc", 8, 374, "Nosferatu's Coil"};
    }
    if (depth >= 125) pieces[2] = caster
        ? HeroPiece{"utp", 3, 24, "Bound by Duty", 4} // Chains of Honor
        : HeroPiece{"utp", 3, 66, "Fortitude", 4};
    if (depth >= 130) pieces[0] = word;
    return kit;
}

constexpr HeroKit HireGear(const Company& company, int depth) {
    if (depth < 80) return {};
    return Outfit(company.monster.id, depth, company.elite, company.unique, company.word);
}

constexpr HeroKit HeroGear(int monster, int depth) {
    if (depth <= 50 || !IsHero(monster)) return {};
    struct Hero {
        const char *exceptional, *elite;
        HeroPiece unique, word;
    };
    // Compiled S14 UniqueItems and Runes indices, in Invader row order.
    constexpr Hero heroes[] = {
        {"am6", "amb", companies[0].unique, {"amb", 4, 70, "Faith", 4}},
        {"9lw", "7lw", {"7lw", 4, 368, "Firelizard's Talons"}, {"7lw", 4, 42, "Chaos", 3}},
        {"9bs", "7bs", companies[4].unique, companies[4].word},
        {"9cl", "7cl", {"7fl", 4, 360, "Stormlash"}, {"7fl", 4, 37, "Heart of the Oak", 4}},
        {"9bw", "7bw", companies[3].unique, {"7bw", 4, 22, "White", 2}},
        {"9fl", "7fl", {"7sc", 4, 371, "Heaven's Light"}, {"7wa", 4, 83, "Death", 5}},
        {"8cs", "6cs", {"6ws", 4, 322, "Mang Song's Lesson"}, companies[3].word},
    };
    const auto& hero = heroes[monster - 1183];
    const bool shield = monster >= 1186 && monster <= 1188;
    if (depth < 70) return {depth, 4, {
        {hero.exceptional, 4}, {"xhm", 1}, {"xtp", 3}, {"xhg", 10}, {"xhb", 9}, {"zhb", 8},
        {shield ? "xsh" : nullptr, 5},
    }};
    auto kit = Outfit(monster, depth, hero.elite, hero.unique, hero.word);
    if (shield) kit.pieces[6] = depth >= 115 ?
        HeroPiece{"uit", 5, 253, "Stormshield"} : HeroPiece{"ush", 5};
    return kit;
}

// Alternate prefixes/suffixes, using one-based rows within the compiled
// MagicPrefix/MagicSuffix tables. Each side has three distinct affix groups.
struct HireMods { int rows[6]; };
constexpr HireMods HireAffixes(int monster, int slot, int depth) {
    const bool caster = Caster(monster);
    switch (slot) {
    case 4:
        // Wands: fire or magic mastery, cast rate. Physical: enhanced damage,
        // speed, Master's damage/AR, flat damage and additional AR.
        if (caster) return {{350, FireCaster(monster) ? 998 : monster == 1189 || monster == 1291 ? 1001 :
                              monster == 1290 ? 1004 : 1013,
                              389, 978, 409, 380}};
        return {{depth < 90 ? 192 : depth < 95 ? 193 : 194, 168, 264, 202, 245, 226}};
    case 5: return {{150, 331, 350, 264, 409, 798}};
    case 1: return {{150, 331, caster ? 351 : 915, 264, caster ? 410 : 961, 798}};
    case 3: return {{150, 318, caster ? 390 : 761, caster ? 818 : 264, 325, 797}};
    case 10: return {{caster ? 370 : 961, caster ? 817 : 170, 150, 386, caster ? 409 : 921, 358}};
    case 9: return {{150, 396, caster ? 351 : 355, 989, caster ? 370 : 374, 254}};
    case 8: return {{150, 318, caster ? 390 : 392, caster ? 817 : 264, caster ? 410 : 412, 798}};
    default: return {};
    }
}
constexpr unsigned HireAffixCount(int depth, bool hero) {
    if (depth < 80) return 0;
    if (depth < 90) return hero ? 3 : 2;
    return depth >= 105 ? 6 : 3 + (depth - 90) / 5;
}
constexpr int HireRollFloor(int low, int high, int depth) {
    return depth <= 80 ? low : depth >= 109 ? high : low + (high - low) * (depth - 80) / 29;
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
constexpr StockClass Variant(const Company& company, unsigned seed, unsigned index) {
    return {company.monster.id + int(Mix(seed ^ Mix(index + 1)) % company.variants), company.monster.ai};
}
struct Plan {
    StockClass nemesis, secondNemesis;
    int hunters, mercenaries;
    const Company* company;
    const Company* reinforcement = nullptr;

    constexpr int ReinforcementCount() const { return reinforcement ? mercenaries / 2 : 0; }
    constexpr void SetSquad(int count, std::uint32_t seed, int selection = -1) {
        mercenaries = count;
        const bool mixed = selection == 5 || (selection < 0 && (Mix(seed ^ 0xb87adc31u) & 1));
        const unsigned lead = selection >= 0 && selection < 5 ? unsigned(selection) : Mix(seed ^ 0xa597bc71u) % 5;
        company = count ? &companies[lead] : nullptr;
        reinforcement = count >= 2 && mixed ?
            &companies[(lead + 1 + Mix(seed ^ 0x2bf4af17u) % 4) % 5] : nullptr;
    }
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
    Plan plan{nemeses[playerClass], other, (first < FirstBP(depth)) + two, 0, nullptr};
    if (squad) plan.SetSquad(SquadSize(depth), seed);
    return plan;
}
}
