#pragma once

#include <string_view>

namespace RoguelikeBosses {
constexpr unsigned kUberStartDepth = 85;
constexpr unsigned kMapBossStartDepth = 80;

// S14 Patch #2: authenticated standalone map bosses, minibosses, class
// invaders. SetBoss alone also matches ordinary pack leaders. Compound or
// oversized encounters stay out: Leoric's guards blocked a compact exit,
// and standalone Uber Mephisto retained more than 400,000 life at depth 85.
constexpr bool IsArenaNeutralBoss(int classId) noexcept {
    switch (classId) {
    case 743: case 746: case 747: case 750: case 753: case 755:
    case 800: case 809: case 826: case 861: case 870:
    case 882: case 883: case 884: case 893: case 894: case 915: case 919:
    case 963: case 964: case 996: case 997: case 1000: case 1025:
    case 1058: case 1060: case 1061: case 1062: case 1063: case 1064:
    case 1092: case 1093: case 1094: case 1096:
    case 1116: case 1117: case 1118: case 1119: case 1120: case 1121: case 1122:
    case 1148: case 1149: case 1166: case 1175:
    case 1183: case 1184: case 1185: case 1186: case 1187: case 1188: case 1189:
    case 1192: case 1194: case 1195: case 1196: case 1242: case 1243:
        return true;
    default:
        return false;
    }
}

constexpr bool HasEligibleArena(int classId, unsigned campaignAct,
    unsigned availableActs) noexcept {
    return campaignAct < 5 ?
        (!availableActs || (availableActs & (1u << campaignAct))) :
        IsArenaNeutralBoss(classId);
}

constexpr bool IsUberName(std::string_view name) noexcept {
    return name.find("Uber") != std::string_view::npos ||
        name.find("Lilith") != std::string_view::npos ||
        name.find("Diablo Clone") != std::string_view::npos;
}

constexpr bool IsUberClass(int classId) noexcept {
    // S14 Patch #2 MonStats hcIdx values retain the S13 Id/NameStr pairs
    // for Diablo Clone, Ubers, Uber Diablo, and Uber Ancients.
    return classId == 333 || classId == 789 ||
        (classId >= 704 && classId <= 709) ||
        (classId >= 989 && classId <= 991);
}

constexpr bool EligibleAtDepth(int nativeNormalLevel, unsigned zoneDepth,
    bool uber) noexcept {
    if (nativeNormalLevel < 1 || zoneDepth < 1 || zoneDepth > 99) return false;
    return uber ? zoneDepth >= kUberStartDepth :
        zoneDepth >= kMapBossStartDepth &&
        nativeNormalLevel <= static_cast<int>(zoneDepth);
}
constexpr bool EligibleCandidateAtDepth(int nativeNormalLevel, unsigned zoneDepth,
    int classId, std::string_view name) noexcept {
    const bool uber = IsUberClass(classId) || IsUberName(name);
    return EligibleAtDepth(nativeNormalLevel, zoneDepth, uber);
}
} // namespace RoguelikeBosses
