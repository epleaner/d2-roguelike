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

// Half the increase at 149. Round away from zero so even small rolls move.
constexpr unsigned DepthIncrease(unsigned depth, unsigned limit, unsigned divisor = 1) noexcept {
    if (depth <= 99) return 0;
    const std::uint64_t extra = depth - 99;
    const auto denominator = (extra + 50) * divisor;
    return static_cast<unsigned>((extra * limit + denominator - 1) / denominator);
}

inline QualityWeights QualityAtDepth(unsigned depth) {
    if (depth > 99) {
        const unsigned normal = 100 - DepthIncrease(depth, 90);
        const unsigned rare = 9000 + DepthIncrease(depth, 900);
        return {normal, 10000 - normal - rare, rare};
    }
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
    bool deepRoll = false;
};

// Only continuous stock properties. Never scale flags, monster IDs, skill
// layers, corruption, or converted event counters. Respect native zero (+1)
// and never reduce an already stronger stock roll to a tuning ceiling.
constexpr int DeepStatValue(unsigned depth, unsigned id, int value) noexcept {
    if (depth <= 99 || !value) return value;
    const bool penalty = (id >= 410 && id <= 413) || (id >= 418 && id <= 421) ||
        (id >= 428 && id <= 431);
    if (value < 0 && !penalty) return value;
    int limit = 0;
    switch (id) {
    case 370: limit = 1000; break;
    case 371: return value; // Gold Find keeps its stock roll at every depth.
    case 372: limit = 300; break;
    case 373: limit = 100; break;
    case 376: case 377: case 378: case 379: case 380: case 381:
    case 382: case 383: case 385: case 386: limit = 65535; break;
    case 414: case 415: case 416: case 417: limit = 50; break;
    case 418: case 419: case 420: case 421: limit = 20; break;
    case 388: case 389: case 390: case 391:
    case 394: case 395: case 405: case 426:
    case 432: case 433: case 434: case 435: case 436:
        limit = 300; break;
    case 396: case 397: case 398: case 399: limit = 40; break;
    case 400: limit = 500; break;
    case 402: limit = 2048; break;
    case 403: limit = 25; break;
    case 392: case 393: case 401: case 404:
    case 406: case 407: case 408: case 409:
    case 410: case 411: case 412: case 413:
    case 428: case 429: case 430: case 431:
        limit = 100; break;
    default: return value;
    }
    if (value >= limit || value <= -limit) return value;
    const int magnitude = value < 0 ? -value : value;
    const int scaled = (std::min)(limit, magnitude + int(DepthIncrease(depth, 3 * magnitude, 2)));
    return value < 0 ? -scaled : scaled;
}

// Resolve once, before preview, focus conversion and snapshotting. Refocusing
// and loading only read these values; neither rolls nor scales them again.
inline void ResolveStats(Roll& roll, unsigned depth) {
    roll.deepRoll = depth > 99;
    for (unsigned i = 0; i < roll.statCount; ++i) {
        auto& stat = roll.stats[i];
        stat.value = DeepStatValue(depth, stat.mapStat, stat.value);
        if (stat.mapStat == 374) roll.areaLevel += stat.value;
        if (stat.mapStat == 372) roll.densityPercent += stat.value;
        if (stat.mapStat == 370) roll.magicFind += stat.value;
        if (stat.mapStat == 405) roll.monsterHealthPercent += stat.value;
    }
}
// Count one representative stat per compound modifier (e.g. attack/cast
// speed and all-resistance penalties), never the label color or player buffs.
constexpr unsigned DangerStrength(const NativeStat& stat, bool deepRoll = false) {
    const unsigned id = stat.mapStat;
    if ((id >= 410 && id <= 413) || id == 428 || (deepRoll && id == 418)) {
        if (stat.value >= 0) return 0;
        return deepRoll ? 7u + unsigned(-(std::max)(-100, stat.value)) / 10 : 6u;
    }
    if (id == 437 || id == 470 || id == 498 || id == 499)
        return 10; // Dolls, Souls, extra boss, Minions of Destruction.
    const bool threat = (id >= 388 && id <= 392) || id == 405 ||
        id == 407 || id == 408 || id == 426 || id == 427 ||
        (id >= 432 && id <= 436);
    const bool extraThreat = (id >= 394 && id <= 404) || id == 406 || id == 409 ||
        (id >= 414 && id <= 417) || id == 377 || id == 379 || id == 381 || id == 383 || id == 386;
    if (stat.value <= 0 || (!threat && !(deepRoll && extraThreat))) return 0;
    if (deepRoll && id != 427)
        return 4u + (std::min)(unsigned(stat.value), 300u) / 10u;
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
        strength += DangerStrength(roll.stats[i], roll.deepRoll);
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
    const unsigned minimum = result.quality == Quality::Magic ? 1u : 2u;
    const unsigned target = depth <= 99 ?
        static_cast<unsigned>(std::uniform_int_distribution<int>(minimum, minimum + 1)(random)) :
        minimum + (std::uniform_int_distribution<unsigned>(0, 9999)(random) <
            5000 + DepthIncrease(depth, 4500));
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
