#pragma once

#include "RoguelikeLoot.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
// A run level is progression depth, not a DRLG area ID or a map item's ilvl.
// S14 Patch #2 ItemStatCost retains the mapped S13 stat IDs and names;
// stat 375 changes ordinary Save Bits from 5 to 10 in the S14 data.
namespace RoguelikeAffixes {
enum class Quality { Normal, Magic, Rare };
struct QualityWeights {
    unsigned normal = 0;
    unsigned magic = 0;
    unsigned rare = 0;
};

inline QualityWeights QualityAtDepth(unsigned depth) {
    const unsigned progress = depth < 1 ? 0 : depth - 1;
    const unsigned normalProgress = (std::min)(progress, 18u);
    const unsigned rareProgress = (std::min)(progress, 35u);
    const unsigned normal = 9000 - 8900 * normalProgress / 18;
    const unsigned rare = 100 + 8900 * rareProgress * rareProgress / (35 * 35);
    return {normal, 10000 - normal - rare, rare};
}

inline Quality QualityFromRoll(unsigned depth, unsigned roll) {
    const QualityWeights weights = QualityAtDepth(depth);
    if (roll < weights.normal) return Quality::Normal;
    if (roll < weights.normal + weights.magic) return Quality::Magic;
    return Quality::Rare;
}

template <class Random>
Quality RollQuality(unsigned depth, Random& random) {
    return QualityFromRoll(
        depth, std::uniform_int_distribution<unsigned>(0, 9999)(random));
}


// Tier mask bits correspond to t1m, t2m, t3m, and t4m respectively.
constexpr unsigned TierIndex(unsigned depth) noexcept {
    return depth <= 15 ? 0u : depth <= 30 ? 1u : depth <= 50 ? 2u : 3u;
}

// The caller supplies spawnable stock map-affix rows (and any zone-only row).
struct Candidate {
    unsigned id;
    unsigned group;
    unsigned tierMask;
    unsigned weight;
    bool rareAllowed;
    bool prefix;
};

constexpr unsigned kElevated = 0x10000;
struct Modifier { unsigned id = 0; };
struct NativeStat {
    unsigned mapStat = 0;
    unsigned layer = 0;
    unsigned category = 0;
    int value = 0;
};
struct Roll {
    Quality quality = Quality::Normal;
    std::array<Modifier, 3> modifiers{};
    unsigned count = 0;
    std::array<NativeStat, 48> stats{};
    unsigned statCount = 0;
    // Only the active prefix is applied or displayed. Keep original values
    // in the tail for reversible reward Edicts and legacy route snapshots.
    unsigned convertedCount = 0;
    unsigned rewardBonusBP = 0;
    int areaLevel = 0;
    int densityPercent = 0;
    int magicFind = 0;
    int monsterHealthPercent = 0;
};
// Count one representative stat per compound modifier (e.g. attack/cast
// speed and all-resistance penalties), never the label color or player buffs.
constexpr unsigned DangerStrength(const NativeStat& stat) {
    const unsigned id = stat.mapStat;
    if ((id >= 410 && id <= 413) || id == 428)
        return stat.value < 0 ? 6u : 0u;
    if (id == 437 || id == 470 || id == 498 || id == 499)
        return 10; // Dolls, Souls, extra boss, Minions of Destruction.
    const bool threat = (id >= 388 && id <= 392) || id == 405 ||
        id == 407 || id == 408 || id == 426 || id == 427 ||
        (id >= 432 && id <= 436);
    if (!threat || stat.value <= 0) return 0;
    return 3u + (std::min)(unsigned(stat.value), 100u) / 15u;
}
inline void ApplyRewardFocus(Roll& roll, RoguelikeLoot::RewardFocus focus,
    unsigned depth, bool maxLevel) {
    unsigned strength = 0;
    const unsigned total = roll.statCount + roll.convertedCount;
    roll.areaLevel = roll.magicFind = 0;
    const auto keep = [&](NativeStat& stat) {
        unsigned divisor = 1;
        switch (stat.mapStat) {
        case 370:
            if (focus != RoguelikeLoot::RewardFocus::Socketables) {
                roll.magicFind += stat.value;
                return true;
            }
            divisor = 5;
            break;
        case 373:
            if (!maxLevel) return true;
            break;
        case 374:
            if (depth < 99) {
                stat.value = (std::min)(stat.value, 99 - int(depth));
                roll.areaLevel = stat.value;
                return true;
            }
            break;
        case 400: // Flat physical reduction can absorb every hit, including pets'.
        case 402: // Monster life regeneration.
        case 403: // Monster life leech.
            // Through the last Stygian tier, convert map defenses that can
            // negate finishing hits. Native zero entries still apply +1.
            if (TierIndex(depth) == 3 || stat.value < 0) return true;
            break;
        case 375: // Legacy Champion's offers.
            divisor = 5;
            break;
        case 494: case 495: case 496: case 497: case 502: case 506:
            break;
        default: return true;
        }
        strength += static_cast<unsigned>((std::clamp)(stat.value, 1, 10000) + int(divisor) - 1) / divisor;
        return false;
    };
    unsigned active = 0;
    for (unsigned i = 0; i < total; ++i) {
        if (!keep(roll.stats[i])) continue;
        strength += DangerStrength(roll.stats[i]);
        if (i != active) std::swap(roll.stats[i], roll.stats[active]);
        ++active;
    }
    roll.statCount = active;
    roll.convertedCount = total - active;
    roll.rewardBonusBP = RoguelikeLoot::MapRewardBonusBP(focus, strength);
}

// S14 Patch #2 retains map-stat IDs 503 and 187; the S13-derived categories
// 2006/2008 still require native S14 consumer verification.
inline constexpr NativeStat kWarlordMapCorruption{503, 0, 2006, 100};
inline constexpr NativeStat kWarlordBossCorruptedUnique{187, 0, 2008, 1};

inline bool EnsureWarlordBossCorruption(Roll& roll) noexcept {
    if (roll.statCount > roll.stats.size()) return false;
    unsigned mapCorruptionCount = 0, bossUniqueCount = 0;
    for (unsigned i = 0; i < roll.statCount; ++i) {
        const NativeStat& stat = roll.stats[i];
        if (stat.mapStat == kWarlordMapCorruption.mapStat) {
            if (stat.layer != kWarlordMapCorruption.layer ||
                stat.category != kWarlordMapCorruption.category ||
                stat.value != kWarlordMapCorruption.value) return false;
            ++mapCorruptionCount;
        } else if (stat.mapStat == kWarlordBossCorruptedUnique.mapStat) {
            if (stat.layer != kWarlordBossCorruptedUnique.layer ||
                stat.category != kWarlordBossCorruptedUnique.category ||
                stat.value != kWarlordBossCorruptedUnique.value) return false;
            ++bossUniqueCount;
        }
    }
    if (mapCorruptionCount == 1 && bossUniqueCount == 1) return true;
    if (mapCorruptionCount || bossUniqueCount ||
        roll.stats.size() - roll.statCount < 2) return false;
    roll.stats[roll.statCount++] = kWarlordMapCorruption;
    roll.stats[roll.statCount++] = kWarlordBossCorruptedUnique;
    return true;
}


// Zone depth starts at one in the authored first arena. The rolled area bonus
// changes native monster/area level, while the stock map-item affix evaluator
// keeps its own independent item level.
inline int ZoneLevel(unsigned depth, int areaBonus) {
    const int level = static_cast<int>(depth) + areaBonus;
    return level > 99 ? 99 : level;
}

// PD2's map-world density consumer multiplies single-precision values and
// truncates to an integer. Integer percentage math can disagree by one (17%).
inline int NativeDensity(int baseline, int percent) {
    const float multiplier = 1.0f + static_cast<float>(percent) / 100.0f;
    return static_cast<int>(static_cast<float>(baseline) * multiplier);
}

inline const char* Name(Quality quality) {
    switch (quality) {
    case Quality::Normal: return "Normal";
    case Quality::Magic: return "Magic";
    case Quality::Rare: return "Rare";
    }
    return "Unknown";
}

template <class Random>
Roll Generate(unsigned depth, const Candidate* pool, std::size_t poolCount, Random& random) {
    Roll result;
    if (depth == 0 || pool == nullptr || poolCount == 0) return result;
    const unsigned tierBit = 1u << TierIndex(depth);
    result.quality = RollQuality(depth, random);
    if (result.quality == Quality::Normal) return result;
    const unsigned target = result.quality == Quality::Magic ?
        static_cast<unsigned>(std::uniform_int_distribution<int>(1, 2)(random)) :
        static_cast<unsigned>(std::uniform_int_distribution<int>(2, 3)(random));
    std::array<const Candidate*, 3> selected{};
    unsigned prefixCount = 0, suffixCount = 0;
    while (result.count < target) {
        const auto eligible = [&](const Candidate& candidate) {
            // Draw without dead rows instead of deleting a slot after selection.
            if (candidate.group == 150 || (candidate.id == kElevated && depth >= 99))
                return false;
            if (!(candidate.tierMask & tierBit) || !candidate.weight ||
                (result.quality == Quality::Rare && !candidate.rareAllowed) ||
                (result.quality == Quality::Magic &&
                 (candidate.prefix ? prefixCount : suffixCount))) return false;
            for (unsigned i = 0; i < result.count; ++i)
                if (selected[i]->group == candidate.group) return false;
            return true;
        };
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < poolCount; ++i)
            if (eligible(pool[i])) total += pool[i].weight;
        if (!total) break;
        std::uint64_t choice = std::uniform_int_distribution<std::uint64_t>(1, total)(random);
        for (std::size_t i = 0; i < poolCount; ++i) {
            const Candidate& candidate = pool[i];
            if (!eligible(candidate)) continue;
            if (choice > candidate.weight) {
                choice -= candidate.weight;
                continue;
            }
            selected[result.count] = &candidate;
            result.modifiers[result.count++] = {candidate.id};
            if (candidate.prefix) ++prefixCount;
            else ++suffixCount;
            break;
        }
    }
    return result;
}
} // namespace RoguelikeAffixes
