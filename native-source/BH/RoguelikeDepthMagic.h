#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cwchar>

namespace RoguelikeDepthMagic {
enum class AffixSide { Prefix, Suffix };

struct Effect {
    AffixSide side;
    unsigned affixId;
    unsigned statId;
    unsigned perDepth;
    unsigned divisor;
    unsigned equipmentSlots;
    const wchar_t* tooltip;
    unsigned charmBit;
    unsigned charmStatId;
    std::array<unsigned, 3> extraStats{};
    unsigned base = 0;
    unsigned extraDivisor = divisor;
    unsigned startsAt = 1;
    unsigned stepSize = 1; // Multiply only after rounding down to complete steps.
};

// Slot numbers match the engine's BodyLocation values. Affix-capable effects
// need authenticated statless TXT rows; all target stats must be native-verified.
constexpr unsigned kJewelryAndBoots =
    (1u << 2) | (1u << 6) | (1u << 7) | (1u << 9);
// One entry per ForgeEffect, in saved choice/token order. Each inscription
// has one marker even if several stats scale from it.
inline constexpr std::array<Effect, 20> kEffects{{
    {AffixSide::Suffix, 748, 80, 1, 1, kJewelryAndBoots,
        L"Magic Find", 1u, 324u},
    {AffixSide::Prefix, 1713, 85, 1, 1, kJewelryAndBoots,
        L"Experience Gained", 2u, 251u},
    {AffixSide::Suffix, 0, 0, 3, 20, 0,
        L"All Attributes", 2u, 324u, {1, 2, 3}},
    {AffixSide::Suffix, 0, 76, 1, 4, 0,
        L"Maximum Life", 4u, 324u},
    {AffixSide::Suffix, 0, 77, 1, 4, 0,
        L"Maximum Mana", 8u, 324u},
    {AffixSide::Suffix, 0, 105, 1, 4, 0,
        L"Faster Cast Rate", 1u, 251u},
    {AffixSide::Suffix, 0, 93, 1, 4, 0,
        L"Increased Attack Speed", 4u, 251u},
    {AffixSide::Suffix, 0, 96, 1, 4, 0,
        L"Faster Run/Walk", 1u, 482u},
    {AffixSide::Suffix, 0, 99, 2, 5, 0,
        L"Faster Hit Recovery", 2u, 482u},
    {AffixSide::Suffix, 0, 36, 1, 10, 0,
        L"Physical Damage Reduced", 4u, 482u, {}, 2, 10, 1, 2},
    {AffixSide::Suffix, 0, 119, 1, 2, 0,
        L"Attack Rating", 1u, 492u},
    {AffixSide::Suffix, 0, 60, 1, 10, 0,
        L"Life Stolen per Hit", 2u, 492u, {}, 2, 10, 1, 2},
    {AffixSide::Suffix, 0, 62, 1, 10, 0,
        L"Mana Stolen per Hit", 4u, 492u, {}, 2, 10, 1, 2},
    {AffixSide::Suffix, 0, 39, 1, 2, 0,
        L"All Resistances", 1u, 140u, {41, 43, 45}},
    {AffixSide::Suffix, 0, 86, 1, 10, 0,
        L"Life and Mana After Each Kill", 2u, 140u, {138}, 1, 20},
    {AffixSide::Suffix, 0, 127, 1, 33, 0,
        L"All Skills", 4u, 140u, {}, 1},
    // S14 Rainbow Facets grant positive passive_*_pierce, not negative player resists.
    {AffixSide::Suffix, 0, 333, 1, 5, 0, L"Fire Pierce", 1u, 255u, {}, 0, 5, 5},
    {AffixSide::Suffix, 0, 334, 1, 5, 0, L"Lightning Pierce", 2u, 255u, {}, 0, 5, 5},
    {AffixSide::Suffix, 0, 335, 1, 5, 0, L"Cold Pierce", 4u, 255u, {}, 0, 5, 5},
    {AffixSide::Suffix, 0, 336, 1, 5, 0, L"Poison Pierce", 8u, 255u, {}, 0, 5, 5},
}};

// Marker signatures are independent per stat bank.
inline constexpr unsigned kTomeBankIds[] = {324u, 251u, 482u, 492u, 140u, 255u};
constexpr unsigned kCharmSignature = 16u;
constexpr unsigned kCharmCapacityMask = 15u;
constexpr unsigned kLegacyCharmStatId = 324u;
constexpr unsigned kLegacyCharmBits = 3u;
constexpr unsigned BankCapacityMask(unsigned statId) {
    if (statId == 251u || statId == 482u || statId == 492u || statId == 140u)
        return 7u;
    return kCharmCapacityMask;
}
constexpr int BankSignature(unsigned statId) {
    return statId == 482u || statId == 492u ? 8 : static_cast<int>(kCharmSignature);
}
constexpr unsigned RegisteredCharmBits(unsigned statId) {
    unsigned bits = 0;
    for (const Effect& effect : kEffects)
        if (effect.charmStatId == statId)
            bits |= effect.charmBit;
    return bits;
}
constexpr unsigned DecodeMask(int value, int signature, unsigned allowedBits) {
    if (value <= signature || value > signature + static_cast<int>(kCharmCapacityMask))
        return 0u;
    const unsigned bits = static_cast<unsigned>(value - signature);
    return (bits & ~allowedBits) ? 0u : bits;
}
constexpr unsigned BankMask(unsigned statId, int value) {
    return DecodeMask(value, BankSignature(statId), RegisteredCharmBits(statId));
}
constexpr unsigned LegacyCharmMask(int value) {
    return DecodeMask(value, static_cast<int>(kCharmSignature), kLegacyCharmBits);
}

using Inscriptions = std::array<bool, kEffects.size()>;
template <class ReadStat>
Inscriptions ReadTome(ReadStat read) {
    Inscriptions active{};
    for (unsigned stat : kTomeBankIds) {
        const unsigned mask = BankMask(stat, read(stat));
        if (!mask) continue;
        for (std::size_t i = 0; i < active.size(); ++i)
            if (kEffects[i].charmStatId == stat)
                active[i] = (mask & kEffects[i].charmBit) != 0;
    }
    return active;
}

// PD2 draws property lines bottom-up. Insert before the first status line
// in the buffer so depth appears below statuses and above ordinary modifiers.
template <typename Label>
inline std::size_t DepthAffixOffset(const wchar_t* out, std::size_t length, Label label) {
    // S14 ItemStatCost equipment markers: Corrupted, Desecrated, Mirrored.
    for (unsigned id : {360u, 206u, 486u}) {
        if (!length) break;
        const wchar_t* marker = label(id);
        if (!marker || !*marker) continue;
        const wchar_t* found = std::wcsstr(out, marker);
        if (!found || found >= out + length) continue;
        while (found > out && found[-1] != L'\n') --found;
        length = static_cast<std::size_t>(found - out);
    }
    return length;
}

inline void InsertDepthAffix(wchar_t* out, std::size_t capacity, std::size_t& length,
        std::size_t& insert, const wchar_t* line, std::size_t count) {
    const bool separator = insert && out[insert - 1] != L'\n';
    const std::size_t added = count + separator + 1;
    if (added >= capacity - length) return;
    if (insert < length)
        std::wmemmove(out + insert + added, out + insert, length - insert);
    if (separator) out[insert++] = L'\n';
    std::wmemcpy(out + insert, line, count);
    insert += count;
    out[insert++] = L'\n';
    length += added;
    out[length] = 0;
}

// This dedicated base has independent stat banks only at normal quality.
constexpr bool TomeCode(const char* code) {
    return code && code[0] == 'r' && code[1] == 'm' &&
        code[2] == 't' && (code[3] == ' ' || code[3] == '\0');
}
constexpr bool TomeIdentity(unsigned quality, const char* code) {
    return quality == 2 && TomeCode(code);
}
constexpr bool LegacyCharmCode(const char* code) {
    return code && code[0] == 'c' && code[1] == 'm' &&
        code[2] >= '1' && code[2] <= '3' &&
        (code[3] == ' ' || code[3] == '\0');
}
constexpr bool CharmCode(const char* code) {
    return TomeCode(code) || LegacyCharmCode(code);
}
constexpr bool ValidEffect(const Effect& effect) {
    if (!effect.perDepth || effect.perDepth > 1024 || effect.base > 1024 ||
        !effect.divisor || effect.divisor > 1024 ||
        !effect.stepSize || effect.stepSize > 1024 ||
        !effect.extraDivisor || effect.extraDivisor > 1024 ||
        !effect.tooltip || !*effect.tooltip) return false;
    if (effect.affixId > 65535 || (effect.equipmentSlots & ~0x1ffeu) ||
        bool(effect.affixId) != bool(effect.equipmentSlots)) return false;
    return effect.charmStatId && effect.charmStatId < 511 &&
        effect.charmBit && !(effect.charmBit & (effect.charmBit - 1u)) &&
        !(effect.charmBit & ~BankCapacityMask(effect.charmStatId));
}
template <std::size_t N>
constexpr bool Valid(const std::array<Effect, N>& effects) {
    std::array<bool, 512> usedStats{};
    for (std::size_t i = 0; i < N; ++i) {
        const Effect& effect = effects[i];
        if (!ValidEffect(effect) || effect.statId >= usedStats.size() ||
            usedStats[effect.statId]) return false;
        usedStats[effect.statId] = true;
        for (unsigned stat : effect.extraStats) {
            if (!stat) continue;
            if (stat >= usedStats.size() || usedStats[stat]) return false;
            usedStats[stat] = true;
        }
        for (std::size_t j = 0; j < i; ++j) {
            const Effect& prior = effects[j];
            if ((effect.charmStatId == prior.charmStatId &&
                 effect.charmBit == prior.charmBit) ||
                (effect.affixId && effect.side == prior.side &&
                 effect.affixId == prior.affixId))
                return false;
        }
    }
    return true;
}
static_assert(Valid(kEffects), "invalid or ambiguous run-depth effect registry");

template <std::size_t N>
constexpr unsigned EquipmentSlots(const std::array<Effect, N>& effects) {
    unsigned slots = 0;
    for (const Effect& effect : effects) slots |= effect.equipmentSlots;
    return slots;
}
inline constexpr unsigned kEquipmentSlots = EquipmentSlots(kEffects);

constexpr unsigned Matches(const Effect& effect, const unsigned short* prefixes,
    const unsigned short* suffixes) {
    if (!effect.affixId || !effect.equipmentSlots) return 0;
    const auto* affixes = effect.side == AffixSide::Prefix ? prefixes : suffixes;
    unsigned matches = 0;
    for (unsigned i = 0; i < 3; ++i) matches += affixes[i] == effect.affixId;
    return matches;
}

template <std::size_t N>
constexpr std::array<int, N> Counts(const std::array<Effect, N>& effects,
    const unsigned short* prefixes, const unsigned short* suffixes) {
    std::array<int, N> counts{};
    for (std::size_t i = 0; i < N; ++i)
        counts[i] = static_cast<int>(Matches(effects[i], prefixes, suffixes));
    return counts;
}

constexpr unsigned Bonus(const Effect& effect, unsigned count, unsigned depth,
    bool extra = false) {
    if (depth < effect.startsAt || depth > 99) return 0;
    const unsigned divisor = extra ? effect.extraDivisor : effect.divisor;
    const unsigned steps = effect.perDepth * depth / divisor;
    return count * (effect.base + steps * effect.stepSize);
}

// Keep both values in the server snapshot: one marker can grant life and
// mana at different rates, and each delta must be reversible independently.
using DepthCoefficients = std::array<int, kEffects.size()>;
using DepthValues = std::array<std::array<int, 2>, kEffects.size()>;

// GameState ends sessions on the client. Only the server can discard its
// borrowed stat-list identity, before arming the first run of the next game.
class DepthSession {
    std::atomic<bool> ended{false};
public:
    void EndSession() {
        ended.store(true, std::memory_order_release);
    }

    template<class State>
    void BeginRun(State& state, std::atomic<bool>& active) {
        if (!ended.exchange(false, std::memory_order_acq_rel)) return;
        // Native teardown owns the old list; never detach or debit it here.
        state = {};
        active.store(false, std::memory_order_release);
    }
};

// Publish only the five sheet stats from the server's shared zone list.
// The client's native state packet may carry some, all, or none of them.
inline constexpr std::array<unsigned, 5> kSheetStats{39, 41, 43, 45, 127};
using SheetValues = std::array<int, kSheetStats.size()>;
struct DepthSnapshot {
    unsigned playerId;
    int area;
    unsigned depth;
    SheetValues sheet;
};

constexpr std::array<int, 2> Bonuses(const Effect& effect, unsigned count, unsigned depth) {
    const auto primary = static_cast<int>(Bonus(effect, count, depth));
    const auto extra = effect.extraDivisor == effect.divisor ? primary :
        static_cast<int>(Bonus(effect, count, depth, true));
    return {primary, extra};
}
constexpr DepthValues ScaleBonuses(const DepthCoefficients& counts, unsigned depth) {
    DepthValues target{};
    for (std::size_t i = 0; i < target.size(); ++i)
        if (counts[i]) target[i] = Bonuses(kEffects[i], counts[i], depth);
    return target;
}

// The PD2 property buffer also holds native stats and filter text. Retry
// the entire list with short labels rather than omit inscriptions.
inline bool FormatTomeTooltip(wchar_t* out, std::size_t capacity, unsigned depth,
    const Inscriptions& active) {
    struct Label {
        const wchar_t* rate;
        const wchar_t* total;
    };
    constexpr auto twoPercent = L"+2%, +2% every 10 depths";
    constexpr auto pierce = L"+1% every 5 depths";
    static constexpr Label labels[] = {
        {L"+1% per depth", L"+%u%% Magic Find"},
        {L"+1% per depth", L"+%u%% XP"},
        {L"+0.15 per depth", L"+%u All Stats"},
        {L"+0.25% per depth", L"+%u%% Max Life"},
        {L"+0.25% per depth", L"+%u%% Max Mana"},
        {L"+0.25% per depth", L"+%u%% FCR"},
        {L"+0.25% per depth", L"+%u%% IAS"},
        {L"+0.25% per depth", L"+%u%% FRW"},
        {L"+0.4% per depth", L"+%u%% FHR"},
        {twoPercent, L"+%u%% Phys. DR"},
        {L"+0.5% per depth", L"+%u%% AR"},
        {twoPercent, L"+%u%% Life Steal"},
        {twoPercent, L"+%u%% Mana Steal"},
        {L"+0.5 per depth", L"+%u All Res"},
        {L"Life +1, +1 every 10 depths\nMana +1, +1 every 20 depths", L"+%u Life/+%u Mana per Kill"},
        {L"+1, +1 every 33 depths", L"+%u All Skills"},
        {pierce, L"+%u%% Fire Pierce"},
        {pierce, L"+%u%% Lightning Pierce"},
        {pierce, L"+%u%% Cold Pierce"},
        {pierce, L"+%u%% Poison Pierce"},
    };
    static_assert(sizeof(labels) / sizeof(labels[0]) == kEffects.size());
    if (!capacity) return false;
    *out = 0;
    if (active == Inscriptions{}) {
        constexpr wchar_t empty[] = L"No inscriptions\n";
        constexpr std::size_t size = sizeof(empty) / sizeof(wchar_t);
        if (capacity < size) return false;
        std::wmemcpy(out, empty, size);
        return true;
    }
    for (bool compact : {false, true}) {
        const wchar_t* heading = compact ? L"Run depth\n" : L"\u00ffc8Based on run depth\u00ffc0\n";
        std::size_t used = std::wcslen(heading);
        if (capacity <= used) continue;
        std::wmemcpy(out, heading, used);
        std::size_t i = 0;
        for (; i < active.size(); ++i) {
            if (!active[i]) continue;
            const auto& effect = kEffects[i];
            // Integer bonuses can be dormant for several depths. Preview the
            // first earned amount without granting it early on the server.
            const unsigned firstPoint = effect.base ? 0 :
                (effect.divisor + effect.perDepth - 1) / effect.perDepth;
            const unsigned unlock = firstPoint > effect.startsAt ? firstPoint : effect.startsAt;
            const bool pending = compact && depth < unlock;
            const auto values = Bonuses(effect, 1, pending ? unlock : depth);
            const int n = std::swprintf(out + used, capacity - used, labels[i].total,
                static_cast<unsigned>(values[0]), static_cast<unsigned>(values[1]));
            if (n < 0 || static_cast<std::size_t>(n) + 2 > capacity - used) break;
            used += n;
            if (!compact) {
                const int rate = std::swprintf(out + used, capacity - used, L" (%ls)", labels[i].rate);
                if (rate < 0 || static_cast<std::size_t>(rate) + 2 > capacity - used) break;
                used += rate;
            }
            if (pending) {
                const int suffix = std::swprintf(out + used, capacity - used,
                    L"@%u", unlock);
                if (suffix < 0 || static_cast<std::size_t>(suffix) + 2 > capacity - used) break;
                used += suffix;
            }
            out[used++] = L'\n';
        }
        if (i == active.size()) {
            out[used] = 0;
            return true;
        }
    }
    *out = 0;
    return false;
}
}
