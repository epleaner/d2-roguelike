#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace RoguelikeBosses {
constexpr unsigned kCampaignBossStartDepth = 5;
constexpr unsigned kMapBossStartDepth = 80;

// S14 Patch #2 endgame map bosses, minibosses and class invaders.
// SetBoss and PrimeEvil also identify ordinary pack leaders and encounter adds.
constexpr bool IsArenaNeutralBoss(int classId) noexcept {
    switch (classId) {
    case 743: case 746: case 747: case 750: case 753: case 755:
    case 800: case 809: case 826: case 861: case 870: case 879:
    case 882: case 883: case 884: case 893: case 894: case 915: case 919:
    case 963: case 964: case 996: case 997: case 998: case 1000: case 1025: case 1026:
    case 1058: case 1060: case 1061: case 1062: case 1063: case 1064:
    case 1092: case 1093: case 1094: case 1096:
    case 1103: case 1104: case 1105: case 1112:
    case 1116: case 1117: case 1118: case 1119: case 1120: case 1121: case 1122:
    case 1148: case 1149: case 1166: case 1174: case 1175:
    case 1183: case 1184: case 1185: case 1186: case 1187: case 1188: case 1189:
    case 1192: case 1194: case 1195: case 1196: case 1242: case 1243: case 1244: case 1245:
        return true;
    default:
        return false;
    }
}

constexpr int kUberTristram = 704;
constexpr int kDiabloClone = 789;
constexpr int kRathmaAndMendeln = 933;
constexpr int kLucion = 1112;
constexpr bool DropsScriptedLootOnDeath(int classId) noexcept {
    return classId == kUberTristram || classId == kLucion;
}
constexpr bool IsUberEncounterRoot(int classId) noexcept {
    // PD2's Diablo Clone is 789; 333 is the old LoD world-event class.
    return classId == kDiabloClone || classId == kUberTristram ||
        classId == kRathmaAndMendeln ||
        (classId >= 706 && classId <= 708) ||
        (classId >= 989 && classId <= 991);
}
constexpr std::array<int, 3> EncounterClasses(int classId) noexcept {
    switch (classId) {
    case kUberTristram: return {704, 705, 709};
    case kRathmaAndMendeln: return {933, 934, -1};
    default: return {classId, -1, -1};
    }
}

// The root stays in the normal boss slot for arena selection and rewards.
struct Formation {
    int second = -1, third = -1;
    constexpr unsigned Extras() const noexcept { return third >= 0 ? 2 : second >= 0 ? 1 : 0; }
};
inline constexpr std::array<int, 5> kFinales{156, 211, 242, 243, 544};
constexpr unsigned FinaleBit(int classId) noexcept {
    for (unsigned i = 0; i < kFinales.size(); ++i)
        if (classId == kFinales[i]) return 1u << i;
    return 0;
}
constexpr const wchar_t* FinaleName(int classId) noexcept {
    switch (classId) {
    case 156: return L"Andariel";
    case 211: return L"Duriel";
    case 242: return L"Mephisto";
    case 243: return L"Diablo";
    case 544: return L"Baal";
    default: return nullptr;
    }
}
constexpr int kPairDepth = 60;
constexpr int kTrioDepth = 80;
constexpr bool ValidFormation(Formation formation, int absoluteDepth, int root,
    int superuniqueId) noexcept {
    if (!formation.Extras()) return true;
    return superuniqueId == -1 && FinaleBit(root) && FinaleBit(formation.second) &&
        absoluteDepth >= kPairDepth && (formation.third == -1 ||
            (absoluteDepth >= kTrioDepth && FinaleBit(formation.third)));
}
template<class Random>
std::array<int, 3> RollFormation(int depth, int root, unsigned eligible,
    unsigned ticket, Random& random) {
    std::array<int, 3> roster{root, -1, -1};
    if (depth < kPairDepth || !eligible || IsUberEncounterRoot(root) || root == kLucion ||
        ticket >= (depth >= kTrioDepth ? 11u : 8u)) return roster;
    std::array<int, 5> pool{};
    unsigned count = 0;
    for (int id : kFinales)
        if (eligible & FinaleBit(id)) pool[count++] = id;
    // Independent picks with replacement: repeats are distinct server units.
    for (unsigned i = 0; i < (ticket < 8 ? 2u : 3u); ++i)
        roster[i] = pool[random() % count];
    return roster;
}
constexpr std::array<int, 3> Roster(int root, Formation formation) noexcept {
    if (formation.Extras()) return {root, formation.second, formation.third};
    return EncounterClasses(root);
}

struct BossDefeats {
    std::array<std::uint32_t, 3> ids{};
    unsigned defeated = 0;
    unsigned expected = 0;

    bool Contains(std::uint32_t id) const noexcept {
        return id && (id == ids[0] || id == ids[1] || id == ids[2]);
    }
    void Record(std::uint32_t id) noexcept {
        for (std::size_t i = 0; i < ids.size(); ++i)
            if (id && id == ids[i]) defeated |= 1u << i;
    }
    unsigned Spawned() const noexcept {
        return ids[2] ? 3u : ids[1] ? 2u : ids[0] ? 1u : 0u;
    }
    bool Append(std::uint32_t id) noexcept {
        const unsigned index = Spawned();
        if (!id || index >= ids.size() || Contains(id)) return false;
        ids[index] = id;
        return true;
    }
    bool Complete(Formation formation = {}) const noexcept {
        const unsigned required = formation.Extras() ? formation.Extras() + 1 :
            expected ? expected : Spawned();
        return required && Spawned() == required && defeated == (1u << required) - 1;
    }
};

struct EncounterReward {
    const char* code = nullptr;
    const char* unique = nullptr;
};
constexpr std::array<EncounterReward, 2> ScriptedRewards(int classId) noexcept {
    switch (classId) {
    case 707: return {{{"dhn "}}};
    case 706: return {{{"mbr "}}};
    case 708: return {{{"bey "}}};
    case kUberTristram: return {{{"cm2 ", "Hellfire Torch"}, {"dcho"}}};
    case kDiabloClone: return {{{"cm1 ", "Annihilus"}}};
    case kRathmaAndMendeln: return {{{"cwss"}}};
    default: return {};
    }
}

// S14 rarity-zero unique rows. One winning ticket per name out of
// kExclusiveOneIn * pool size, not an independent roll for each name.
constexpr unsigned kExclusiveOneIn = 200;
constexpr int kExclusiveLevel = 131;
inline constexpr std::array<EncounterReward, 5> kCloneExclusives{{
    {"utb ", "Itheraels Path"}, {"uh9 ", "Overlords Helm"}, {"uth ", "Dark Abyss"},
    {"7qr ", "Aidans Scar"}, {"7bs ", "Hadriels Hand"},
}};
inline constexpr std::array<EncounterReward, 3> kRathmaExclusives{{
    {"rbe ", "Band of Skulls"}, {"rar ", "Cage of the Unsullied"}, {"ram ", "The Third Eye"},
}};

constexpr unsigned ExclusivePoolSize(int classId) noexcept {
    if (classId == kDiabloClone) return kCloneExclusives.size();
    if (classId == kRathmaAndMendeln) return kRathmaExclusives.size();
    return 0;
}
constexpr unsigned ExclusiveTicketCount(int classId) noexcept {
    return kExclusiveOneIn * ExclusivePoolSize(classId);
}
constexpr EncounterReward ExclusiveReward(int classId, unsigned ticket) noexcept {
    if (ticket >= ExclusivePoolSize(classId)) return {};
    return classId == kDiabloClone ? kCloneExclusives[ticket] : kRathmaExclusives[ticket];
}
constexpr const char* ExclusiveName(std::string_view code) noexcept {
    for (const auto& item : kCloneExclusives)
        if (code == std::string_view(item.code, 3)) return item.unique;
    for (const auto& item : kRathmaExclusives)
        if (code == std::string_view(item.code, 3)) return item.unique;
    return nullptr;
}

// 20 unique tickets split evenly among four or five level-eligible names.
constexpr unsigned kLucionAmuletRolls = 80;
constexpr const char* LucionUniqueAmulet(unsigned ticket, int itemLevel) noexcept {
    if (ticket >= kLucionAmuletRolls / 4 || itemLevel < 80) return nullptr;
    constexpr std::array names = {"The Rising Sun", "Highlord's Wrath",
        "Seraph's Hymn", "Mara's Kaleidoscope", "Metalgrid"};
    return names[ticket % (itemLevel >= 85 ? names.size() : names.size() - 1)];
}

// These event rewards are either settled by the run or intentionally omitted.
constexpr bool SuppressNativeEventReward(int classId, std::string_view code,
    int quality) noexcept {
    switch (classId) {
    case kDiabloClone: return code == "cm1" && quality == 7;
    case kRathmaAndMendeln: return code == "cwss";
    case 706: case 707: case 708: return code == "dhn" || code == "bey" || code == "mbr";
    case 989: case 990: case 991: return code == "std" || code == "scrb";
    default: return false;
    }
}

constexpr bool HasEligibleArena(int classId, unsigned campaignAct,
    unsigned availableActs) noexcept {
    return campaignAct < 5 ?
        (!availableActs || (availableActs & (1u << campaignAct))) :
        IsArenaNeutralBoss(classId) || IsUberEncounterRoot(classId);
}

constexpr bool IsUberName(std::string_view name) noexcept {
    return name.find("Uber") != std::string_view::npos ||
        name.find("Lilith") != std::string_view::npos ||
        name.find("Diablo Clone") != std::string_view::npos;
}

constexpr bool IsUberClass(int classId) noexcept {
    // S14 Patch #2 MonStats hcIdx values retain the S13 Id/NameStr pairs
    // for Diablo Clone, Ubers, Uber Diablo, and Uber Ancients.
    return classId == 333 || classId == kDiabloClone || classId == kLucion ||
        (classId >= 704 && classId <= 709) ||
        (classId >= 933 && classId <= 936) ||
        (classId >= 989 && classId <= 991);
}

constexpr bool EligibleAtDepth(int nativeNormalLevel, unsigned zoneDepth,
    bool uber, bool campaign) noexcept {
    if (nativeNormalLevel < 1 || zoneDepth < 1 || zoneDepth > 99) return false;
    return !uber &&
        zoneDepth >= (campaign ? kCampaignBossStartDepth : kMapBossStartDepth) &&
        nativeNormalLevel <= static_cast<int>(zoneDepth);
}
// Act finales keep their Normal campaign milestones even when a loaded
// MonStats row has a lower level. A higher native requirement still wins.
constexpr int ActBossMinimum(int classId) noexcept {
    switch (classId) {
    case 156: return 12; // Andariel
    case 211: return 22; // Duriel
    case 242: return 26; // Mephisto
    case 243: return 40; // Diablo
    case 544: return 60; // Baal
    default: return 0;
    }
}

constexpr bool EligibleCandidate(int nativeNormalLevel, unsigned zoneDepth,
    int playerLevel, int classId, std::string_view name, bool campaign) noexcept {
    if (playerLevel < 1 || playerLevel > 99 || zoneDepth > 99) return false;
    // Noncombat zones advance depth without granting a character level.
    const unsigned level = static_cast<unsigned>(playerLevel);
    const unsigned progress = level < zoneDepth ? level : zoneDepth;
    return static_cast<int>(progress) >= ActBossMinimum(classId) &&
        EligibleAtDepth(nativeNormalLevel, progress, IsUberClass(classId) || IsUberName(name), campaign);
}
} // namespace RoguelikeBosses
