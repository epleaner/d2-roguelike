#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>

namespace RoguelikeSummitGeometry { struct EventPreset; }

namespace RoguelikeProgression {
struct VanillaArea {
    unsigned id = 0;
    unsigned selections = 0;
    std::array<std::uint16_t, 3> levels{};
    std::array<std::uint32_t, 3> densities{};
    const std::uint16_t* normalRoster = nullptr;
    const std::uint16_t* nightmareRoster = nullptr;
    unsigned act = 0; // Zero-based campaign Act, not the destination's engine Act.
};

struct EncounterSelection {
    std::array<std::uint16_t, 4> classes{};
    unsigned count = 0;
    unsigned eligibleClasses = 0;
    unsigned areaLevel = 0;
    unsigned density = 0;
    std::array<std::uint8_t, 4> sourceActs{};
};
constexpr unsigned allCampaignActs = 0x1F;
constexpr unsigned ActBit(unsigned act) noexcept {
    return act < 5 ? 1u << act : 0u;
}

constexpr bool UberArena(int level) noexcept {
    return (level >= 133 && level <= 135) || level == 137 || level == 163 ||
        level == 168 || level == 185 || level == 188;
}

// Keep the physical rows for table validation and pre-fix saved routes.
constexpr bool IsArenaRow(int level) noexcept {
    return (level >= 13 && level <= 16) || (level >= 138 && level <= 254) || UberArena(level);
}

constexpr bool IsRunArenaLevel(int level) noexcept {
    // S14 PvP/BR transitions dismiss the hireling and all pets even when
    // the physical row hosts a completely different event preset.
    return IsArenaRow(level) && level != 15 && level != 157 && level != 159 &&
        level != 166 && (level < 202 || level > 206);
}

inline int ReplacementArena(int original, const std::array<bool, 255>& occupied,
    const std::array<int, 255>& layouts, const std::array<bool, 255>& summit) {
    int fallback = 0;
    for (int level = 254; level >= 138; --level) {
        if (!IsRunArenaLevel(level) || UberArena(level) || occupied[level] || summit[level]) continue;
        if (layouts[level] == layouts[original]) return level;
        if (!fallback) fallback = level;
    }
    return fallback;
}

enum class ArenaUsage { Combat, TinyEvent, Summit, SpaciousCombat, SmallEncounter };
enum class ArenaVisit { Fresh, Retired, Previous };

struct ArenaSlot {
    int level = 0;
    unsigned act = 0;
    int layout = -1;
    bool nonLarge = false;
    bool tiny = false;
    bool summit = false;
    bool tinyEncounter = false;
    ArenaVisit visit = ArenaVisit::Fresh;
    const RoguelikeSummitGeometry::EventPreset* preset = nullptr;
    bool smallEncounter = false;

    bool Supports(ArenaUsage usage,
        const RoguelikeSummitGeometry::EventPreset* requested = nullptr) const {
        if (preset || requested) return preset == requested;
        if (summit || usage == ArenaUsage::Summit) return summit && usage == ArenaUsage::Summit;
        if (usage == ArenaUsage::SmallEncounter) return smallEncounter && nonLarge && !tiny;
        // A preset can replace only an ungenerated extended slot, never a live DS1.
        return usage != ArenaUsage::TinyEvent ||
            (visit == ArenaVisit::Fresh && level >= 138 && tiny);
    }
};

class OfferArenas {
public:
    void Add(ArenaSlot arena, bool available = true) {
        if (!IsRunArenaLevel(arena.level) || UberArena(arena.level)) return;
        if (arena.layout < 0) arena.layout = static_cast<int>(count_);
        // Even an occupied preset owns its role; don't bind a second copy.
        if (!available) arena.level = 0;
        slots_[count_++] = arena;
    }
    template <class Random>
    void Shuffle(Random& random) {
        std::shuffle(slots_.begin(), slots_.begin() + count_, random);
    }
    // Reserve one host per missing preset after shuffling. This is only a
    // planning reservation: an unchosen row stays untouched. Otherwise taking
    // combat every time could permanently exhaust the tiny event layouts.
    void ReserveEventHost(const RoguelikeSummitGeometry::EventPreset& preset, bool rigid) {
        ArenaSlot* host = nullptr;
        for (std::size_t i = 0; i < count_; ++i) {
            auto& slot = slots_[i];
            if (slot.preset == &preset) return;
            if (!slot.Supports(ArenaUsage::TinyEvent) || (rigid && !slot.tinyEncounter)) continue;
            // Prefer less versatile hosts for Markets, but all tiny maps can host one.
            if (!host || (!rigid && host->tinyEncounter && !slot.tinyEncounter))
                host = &slot;
        }
        if (host) host->preset = &preset;
    }
    unsigned AvailableActs() const {
        unsigned acts = 0;
        for (std::size_t i = 0; i < count_; ++i)
            if (slots_[i].level && slots_[i].Supports(ArenaUsage::Combat)) acts |= ActBit(slots_[i].act);
        return acts;
    }
    bool HasForwardArenas(unsigned required) const {
        for (std::size_t i = 0; i < count_ && required; ++i)
            if (slots_[i].level && slots_[i].Supports(ArenaUsage::Combat)) --required;
        return required == 0;
    }
    // The first slot for a chosen layout in the shuffled list is itself uniform.
    template <class Random>
    int TakeLayout(unsigned act, Random& random, bool preferNonLarge = false,
        ArenaUsage usage = ArenaUsage::Combat,
        const RoguelikeSummitGeometry::EventPreset* preset = nullptr) {
        std::array<bool, 121> seen{};
        ArenaSlot* selected = nullptr;
        unsigned totalWeight = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            auto& slot = slots_[i];
            if (!slot.level || (act < 5 && slot.act != act) ||
                !slot.Supports(usage, preset) || (selected && slot.visit > selected->visit))
                continue;
            // Compare visits before deduplicating layouts. A recycled copy
            // must not hide a fresh slot with the same file later in the list.
            if (selected && slot.visit < selected->visit) {
                seen.fill(false);
                totalWeight = 0;
            }
            if (seen[slot.layout]) continue;
            seen[slot.layout] = true;
            const bool preferred = usage == ArenaUsage::SpaciousCombat ?
                !slot.nonLarge : preferNonLarge && slot.nonLarge;
            const unsigned weight = preferred ? 3u : 1u;
            totalWeight += weight;
            if (std::uniform_int_distribution<unsigned>(1, totalWeight)(random) <= weight)
                selected = &slot;
        }
        if (!selected) return 0;
        const int level = selected->level;
        selected->level = 0;
        return level;
    }
    int Take(unsigned act) {
        for (std::size_t i = 0; i < count_; ++i) {
            auto& slot = slots_[i];
            if (slot.level && slot.act == act && slot.Supports(ArenaUsage::Combat)) {
                const int level = slot.level;
                slot.level = 0;
                return level;
            }
        }
        return 0;
    }
private:
    std::array<ArenaSlot, 121> slots_{};
    std::size_t count_ = 0;
};

inline constexpr unsigned maximumMonsterTypes = 4;
constexpr unsigned MaximumMonsterTypesForDepth(unsigned depth) noexcept {
    return depth <= 20 ? 2 : (depth <= 40 ? 3 : maximumMonsterTypes);
}

template <class Random>
unsigned RollMonsterTypeCount(unsigned depth, unsigned availableTypes,
    Random& random) {
    if (!depth || !availableTypes) return 0;
    const unsigned depthMaximum = MaximumMonsterTypesForDepth(depth);
    const unsigned maximum = availableTypes < depthMaximum ?
        availableTypes : depthMaximum;
    return std::uniform_int_distribution<unsigned>(1, maximum)(random);
}
inline constexpr unsigned minimumMobPackSize = 3;

constexpr unsigned MinimumPackAtDepth(int depth) noexcept {
    if (depth < 100) return minimumMobPackSize;
    return minimumMobPackSize + 1 + (std::min)(5, (depth - 100) / 25);
}

constexpr unsigned MissingMobPackMembers(unsigned livingHostiles,
    unsigned requiredHostiles = minimumMobPackSize) noexcept {
    return livingHostiles < requiredHostiles ?
        requiredHostiles - livingHostiles : 0;
}

// Scan vanilla campaign rows in level order, but sample each class only once.
// Reservoir sampling and the seen bitset keep storage fixed and avoid heap work.
constexpr unsigned classCapacity = 1u << 16;
constexpr unsigned rosterSize = 25;
constexpr unsigned maximumDensity = 100000;
using SeenClasses = std::array<std::uint64_t, classCapacity / 64>;

template <class Random>
void SampleUniqueClass(std::uint16_t classId, unsigned sourceAct, SeenClasses& seen,
    Random& random, EncounterSelection& selection) {
    const std::uint64_t mask = std::uint64_t{1} << (classId % 64);
    std::uint64_t& word = seen[classId / 64];
    if (word & mask) return;
    word |= mask;
    ++selection.eligibleClasses;
    if (selection.count < selection.classes.size()) {
        selection.sourceActs[selection.count] = static_cast<std::uint8_t>(sourceAct);
        selection.classes[selection.count++] = classId;
        return;
    }
    const unsigned replacement = std::uniform_int_distribution<unsigned>(
        1, selection.eligibleClasses)(random);
    if (replacement <= selection.classes.size()) {
        selection.classes[replacement - 1] = classId;
        selection.sourceActs[replacement - 1] = static_cast<std::uint8_t>(sourceAct);
    }
}

template <class Spawnable, class Random>
bool CollectRoster(const std::uint16_t* roster, unsigned sourceAct, unsigned validClasses,
    Spawnable& spawnable, const std::array<std::uint16_t, 2>& excludedClasses,
    unsigned excludedCount, SeenClasses& seen, Random& random,
    EncounterSelection& selection) {
    bool hasSpawnable = false;
    for (unsigned slot = 0; slot < rosterSize; ++slot) {
        const std::uint16_t classId = roster[slot];
        if (slot && !classId) break;
        if (classId == 0xFFFF || classId >= validClasses) break;
        if (!spawnable(classId)) continue;
        hasSpawnable = true;
        bool excluded = false;
        for (unsigned index = 0; index < excludedCount; ++index)
            excluded = excluded || classId == excludedClasses[index];
        if (!excluded && ActBit(sourceAct))
            SampleUniqueClass(classId, sourceAct, seen, random, selection);
    }
    return hasSpawnable;
}

inline void RecordAreaDensity(unsigned areaLevel, unsigned density,
    EncounterSelection& selection) {
    if (areaLevel > selection.areaLevel) {
        selection.areaLevel = areaLevel;
        selection.density = density;
    } else if (areaLevel == selection.areaLevel &&
        density < selection.density) {
        selection.density = density;
    }
}

template <class Spawnable, class Random>
bool SelectVanillaEncounters(const VanillaArea* areas, std::size_t areaCount,
    unsigned depth, unsigned classLimit, Spawnable spawnable, Random& random,
    EncounterSelection& selection,
    std::array<std::uint16_t, 2> excludedClasses = {},
    unsigned excludedCount = 0, unsigned availableActs = allCampaignActs) {
    selection = {};
    if (!areas || !depth || !classLimit || excludedCount > excludedClasses.size())
        return false;

    const unsigned depthLimit = depth < 99 ? depth : 99;
    const unsigned validClasses = classLimit < classCapacity ?
        classLimit : classCapacity;
    SeenClasses seen{};
    for (std::size_t areaIndex = 0; areaIndex < areaCount; ++areaIndex) {
        const VanillaArea& area = areas[areaIndex];
        if (!area.id || area.id == 20 || area.id >= 138 || !area.selections ||
            !area.normalRoster || !area.nightmareRoster)
            continue;
        for (unsigned difficulty = 0; difficulty < 3; ++difficulty) {
            const unsigned areaLevel = area.levels[difficulty];
            const unsigned density = area.densities[difficulty];
            if (!areaLevel || areaLevel > depthLimit || !density ||
                density > maximumDensity)
                continue;
            const std::uint16_t* roster = difficulty == 0 ?
                area.normalRoster : area.nightmareRoster;
            const unsigned act = (availableActs & ActBit(area.act)) ? area.act : 5u;
            if (CollectRoster(roster, act, validClasses, spawnable, excludedClasses,
                    excludedCount, seen, random, selection))
                RecordAreaDensity(areaLevel, density, selection);
        }
    }

    if (selection.count && selection.density) {
        const unsigned candidateCount = selection.count;
        const unsigned rosterCount =
            RollMonsterTypeCount(depth, candidateCount, random);
        for (unsigned index = 0; index < rosterCount; ++index) {
            const unsigned selected = std::uniform_int_distribution<unsigned>(
                index, candidateCount - 1)(random);
            const std::uint16_t current = selection.classes[index];
            selection.classes[index] = selection.classes[selected];
            selection.classes[selected] = current;
            const auto act = selection.sourceActs[index];
            selection.sourceActs[index] = selection.sourceActs[selected];
            selection.sourceActs[selected] = act;
        }
        selection.count = rosterCount;
        return true;
    }
    selection = {};
    return false;
}
enum class ForgeEffect : std::uint8_t {
    MagicFind, Experience, Attributes, MaximumLife, MaximumMana, FasterCastRate,
    IncreasedAttackSpeed, FasterRunWalk, FasterHitRecovery,
    PhysicalDamageReduction, AttackRating, LifeSteal, ManaSteal,
    AllResistances, LifeAndManaAfterEachKill, AllSkills,
    FirePierce, LightningPierce, ColdPierce, PoisonPierce
};

inline constexpr unsigned forgeEffectCount = 20;
inline constexpr unsigned forgeChanceDenominator = 5;

inline constexpr const char* forgeTokens[] = {
    "fg1", "fg2", "fg3", "fg4", "fg5", "fg6", "fg7",
    "fg8", "fg9", "fga", "fgb", "fgc", "fgd", "fge", "fgf", "fgg",
    "fgh", "fgi", "fgj", "fgk"
};
inline constexpr const wchar_t* forgeOutcomes[] = {
    L"Magic Find", L"Experience", L"All Attributes", L"Maximum Life",
    L"Maximum Mana", L"Faster Cast Rate", L"Increased Attack Speed",
    L"Faster Run/Walk", L"Faster Hit Recovery",
    L"Physical Damage Reduction", L"Attack Rating", L"Life Steal",
    L"Mana Steal", L"All Resistances", L"Life and Mana After Each Kill", L"All Skills",
    L"Fire Pierce", L"Lightning Pierce", L"Cold Pierce", L"Poison Pierce"
};
static_assert(sizeof(forgeTokens) / sizeof(*forgeTokens) == forgeEffectCount);
static_assert(sizeof(forgeOutcomes) / sizeof(*forgeOutcomes) == forgeEffectCount);

constexpr const char* ForgeToken(ForgeEffect effect) noexcept {
    const unsigned index = static_cast<unsigned>(effect);
    return index < forgeEffectCount ? forgeTokens[index] : nullptr;
}

constexpr const wchar_t* ForgeOutcome(ForgeEffect effect) noexcept {
    const unsigned index = static_cast<unsigned>(effect);
    return index < forgeEffectCount ? forgeOutcomes[index] : nullptr;
}
constexpr bool ForgeChoiceReopensPortals(int selection,
    bool tokenDropped) noexcept {
    return selection >= 0 && tokenDropped;
}

inline constexpr unsigned firstForgeDepth = 5;
template <class Random>
bool RollForgeOffer(unsigned depth, Random& random) {
    if (depth <= firstForgeDepth) return depth == firstForgeDepth;
    return std::uniform_int_distribution<unsigned>(0,
        forgeChanceDenominator - 1)(random) == 0;
}

template <class Random>
unsigned SelectForgeEffects(const std::array<bool, forgeEffectCount>& excluded,
    Random& random, std::array<ForgeEffect, 3>& selected) {
    selected = {};
    std::array<ForgeEffect, forgeEffectCount> eligible{};
    unsigned eligibleCount = 0;
    for (unsigned index = 0; index < forgeEffectCount; ++index)
        if (!excluded[index])
            eligible[eligibleCount++] = static_cast<ForgeEffect>(index);
    const unsigned count = eligibleCount < selected.size() ?
        eligibleCount : static_cast<unsigned>(selected.size());
    for (unsigned index = 0; index < count; ++index) {
        const unsigned swap = std::uniform_int_distribution<unsigned>(
            index, eligibleCount - 1)(random);
        const ForgeEffect effect = eligible[index];
        eligible[index] = eligible[swap];
        eligible[swap] = effect;
        selected[index] = eligible[index];
    }
    return count;
}

enum class OfferKind {
    Monster, Market, Sanctuary, Chest, Boss, Forge, Armory, EvilUrns, Imbue, Malus, TreasureFallen
};

struct OfferWeights {
    std::uint16_t monster = 0;
    std::uint16_t market = 0;
    std::uint16_t sanctuary = 0;
    std::uint16_t chest = 0;
    std::uint16_t boss = 0;
    std::uint16_t armory = 0;
    std::uint16_t evilUrns = 0;
    std::uint16_t imbue = 0;
    std::uint16_t malus = 0;
    std::uint16_t treasureFallen = 0;
};

inline constexpr unsigned offerBasisPoints = 10000;

constexpr unsigned OfferWeightForDepth(unsigned depth) {
    const unsigned bounded = depth == 0 ? 1 : (depth > 30 ? 30 : depth);
    return 250 + ((bounded - 1) * 350 + 14) / 29;
}

constexpr OfferWeights OfferWeightsForDepth(unsigned depth, bool allowMarket) {
    const unsigned ramp = OfferWeightForDepth(depth);
    const unsigned market = allowMarket ? ramp : 0;
    const unsigned sanctuary = ramp;
    const unsigned chest = depth < 5 ? 0 : 500;
    const std::uint16_t rareEvent = depth < 5 ? 0 : 100;
    const unsigned boss = depth < 5 ? 0 : 500;
    const unsigned monster = offerBasisPoints - market - sanctuary - chest - boss - 5 * rareEvent;
    return {static_cast<std::uint16_t>(monster),
        static_cast<std::uint16_t>(market),
        static_cast<std::uint16_t>(sanctuary),
        static_cast<std::uint16_t>(chest),
        static_cast<std::uint16_t>(boss), rareEvent, rareEvent, rareEvent, rareEvent, rareEvent};
}

constexpr OfferKind ChooseOfferKind(unsigned depth, unsigned roll,
    bool allowMarket) {
    const OfferWeights weights = OfferWeightsForDepth(depth, allowMarket);
    unsigned remaining = roll % offerBasisPoints;
    if (remaining < weights.monster) return OfferKind::Monster;
    remaining -= weights.monster;
    if (remaining < weights.malus) return OfferKind::Malus;
    remaining -= weights.malus;
    if (remaining < weights.treasureFallen) return OfferKind::TreasureFallen;
    remaining -= weights.treasureFallen;
    if (remaining < weights.imbue) return OfferKind::Imbue;
    remaining -= weights.imbue;
    if (remaining < weights.evilUrns) return OfferKind::EvilUrns;
    remaining -= weights.evilUrns;
    if (remaining < weights.market) return OfferKind::Market;
    remaining -= weights.market;
    if (remaining < weights.sanctuary) return OfferKind::Sanctuary;
    remaining -= weights.sanctuary;
    if (remaining < weights.chest) return OfferKind::Chest;
    if (remaining - weights.chest < weights.armory) return OfferKind::Armory;
    return OfferKind::Boss;
}

constexpr bool CanOfferKind(OfferKind kind, bool allowMarket) {
    return kind != OfferKind::Market || allowMarket;
}

constexpr int SelectFreshRunRoot(bool towerFresh,
    const std::array<bool, 255>& arenaFresh) {
    if (towerFresh) return 20;
    for (unsigned level = 13; level <= 254; ++level) {
        if (level == 17) level = 138;
        if (arenaFresh[level] && IsRunArenaLevel(level) && !UberArena(level)) return static_cast<int>(level);
    }
    return 0;
}

} // namespace RoguelikeProgression
