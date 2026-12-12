#pragma once

#include <array>
#include <cstddef>
#include <cwchar>

namespace RoguelikeDepthMagic {
enum class AffixSide { Prefix, Suffix };

struct Effect {
    AffixSide side;
    unsigned affixId;
    unsigned statId;
    unsigned perDepth;
    unsigned maxDepth;
    unsigned equipmentSlots;
    const wchar_t* tooltip;
    unsigned charmBit;
    unsigned charmStatId;
    unsigned divisor = 1;
    bool tomeIntrinsic = false;
    std::array<unsigned, 3> extraStats{};
};

// Slot numbers match the engine's BodyLocation values. Affix-capable effects
// need authenticated statless TXT rows; all target stats must be native-verified.
constexpr unsigned kJewelryAndBoots =
    (1u << 2) | (1u << 6) | (1u << 7) | (1u << 9);
inline constexpr std::array<Effect, 14> kEffects{{
    {AffixSide::Suffix, 748, 80, 1, 99, kJewelryAndBoots,
        L"Magic Find", 1u, 324u},
    {AffixSide::Prefix, 1713, 85, 1, 99, kJewelryAndBoots,
        L"Experience Gained", 2u, 251u},
    {AffixSide::Suffix, 0, 39, 1, 60, 0,
        L"All Resistances", 0, 0, 2, true, {41, 43, 45}},
    {AffixSide::Suffix, 0, 0, 3, 60, 0,
        L"All Attributes", 2u, 324u, 20, false, {1, 2, 3}},
    {AffixSide::Suffix, 0, 76, 1, 60, 0,
        L"Maximum Life", 4u, 324u, 4},
    {AffixSide::Suffix, 0, 77, 1, 60, 0,
        L"Maximum Mana", 8u, 324u, 4},
    {AffixSide::Suffix, 0, 105, 1, 60, 0,
        L"Faster Cast Rate", 1u, 251u, 4},
    {AffixSide::Suffix, 0, 93, 1, 60, 0,
        L"Increased Attack Speed", 4u, 251u, 4},
    {AffixSide::Suffix, 0, 96, 1, 60, 0,
        L"Faster Run/Walk", 1u, 482u, 4},
    {AffixSide::Suffix, 0, 99, 2, 60, 0,
        L"Faster Hit Recovery", 2u, 482u, 5},
    {AffixSide::Suffix, 0, 36, 1, 60, 0,
        L"Physical Damage Reduced", 4u, 482u, 20},
    {AffixSide::Suffix, 0, 119, 1, 60, 0,
        L"Attack Rating", 1u, 492u, 2},
    {AffixSide::Suffix, 0, 60, 1, 60, 0,
        L"Life Stolen per Hit", 2u, 492u, 20},
    {AffixSide::Suffix, 0, 62, 1, 60, 0,
        L"Mana Stolen per Hit", 4u, 492u, 20},
}};

// Marker signatures are independent per stat bank.
constexpr unsigned kCharmSignature = 16u;
constexpr unsigned kCharmCapacityMask = 15u;
constexpr unsigned kLegacyCharmStatId = 324u;
constexpr unsigned kLegacyCharmBits = 3u;
constexpr unsigned BankCapacityMask(unsigned statId) {
    if (statId == 251u || statId == 482u || statId == 492u) return 7u;
    return kCharmCapacityMask;
}
constexpr int BankSignature(unsigned statId) {
    return statId == 482u || statId == 492u ? 8 : static_cast<int>(kCharmSignature);
}
constexpr unsigned RegisteredCharmBits(unsigned statId) {
    unsigned bits = 0;
    for (const Effect& effect : kEffects)
        if (!effect.tomeIntrinsic && effect.charmStatId == statId)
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
template <std::size_t N>
constexpr bool Valid(const std::array<Effect, N>& effects) {
    for (std::size_t i = 0; i < N; ++i) {
        const Effect& effect = effects[i];
        if (effect.statId > 511 || !effect.perDepth ||
            effect.perDepth > 1024 || !effect.divisor || effect.divisor > 1024 ||
            !effect.maxDepth || effect.maxDepth > 99 || !effect.tooltip || !*effect.tooltip)
            return false;
        const bool tomeOnly = !effect.tomeIntrinsic && !effect.affixId &&
            !effect.equipmentSlots;
        if (effect.tomeIntrinsic) {
            if (effect.affixId || effect.equipmentSlots || effect.charmStatId || effect.charmBit)
                return false;
        } else {
            if ((!tomeOnly && (!effect.affixId || effect.affixId > 65535 ||
                               !effect.equipmentSlots ||
                               (effect.equipmentSlots & ~0x1ffeu))) ||
                !effect.charmStatId || effect.charmStatId >= 511 ||
                !effect.charmBit || (effect.charmBit & (effect.charmBit - 1u)) ||
                (effect.charmBit & ~BankCapacityMask(effect.charmStatId)))
                return false;
        }
        const std::array<unsigned, 4> stats = {
            effect.statId, effect.extraStats[0], effect.extraStats[1], effect.extraStats[2]};
        for (std::size_t a = 0; a < stats.size(); ++a) {
            if (a && !stats[a]) continue;
            if (stats[a] > 511) return false;
            for (std::size_t b = 0; b < a; ++b)
                if (stats[a] == stats[b]) return false;
            for (std::size_t j = 0; j < i; ++j)
                if (stats[a] == effects[j].statId ||
                    (stats[a] && (stats[a] == effects[j].extraStats[0] ||
                                  stats[a] == effects[j].extraStats[1] ||
                                  stats[a] == effects[j].extraStats[2]))) return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            const Effect& prior = effects[j];
            if (effect.tomeIntrinsic || prior.tomeIntrinsic) continue;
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
    if (effect.tomeIntrinsic || !effect.affixId || !effect.equipmentSlots) return 0;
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

constexpr unsigned Bonus(const Effect& effect, unsigned count, unsigned depth) {
    if (depth > 99) return 0;
    return count * (effect.perDepth * (depth < effect.maxDepth ? depth : effect.maxDepth) /
        effect.divisor);
}

// Keep the full descriptions on smaller Tomes. The client shares its limited
// name buffer with the bonuses, so retry the entire list rather than omit stats.
inline bool FormatTomeTooltip(wchar_t* out, std::size_t capacity, unsigned depth,
    const std::array<bool, kEffects.size()>& active) {
    struct Label { const wchar_t* full; const wchar_t* shortForm; };
    static constexpr Label labels[] = {
        {L"%u%% Better Chance of Getting Magic Items", L"%u%% Magic Find"},
        {L"+%u%% to Experience Gained", L"+%u%% XP"},
        {L"All Resistances +%u", L"All Resistances +%u"},
        {L"+%u to All Attributes", L"+%u All Stats"},
        {L"Increase Maximum Life %u%%", L"+%u%% Max Life"},
        {L"Increase Maximum Mana %u%%", L"+%u%% Max Mana"},
        {L"%u%% Faster Cast Rate", L"%u%% FCR"},
        {L"%u%% Increased Attack Speed", L"%u%% IAS"},
        {L"%u%% Faster Run/Walk", L"%u%% FRW"},
        {L"%u%% Faster Hit Recovery", L"%u%% FHR"},
        {L"Physical Damage Reduced by %u%%", L"%u%% Phys. DR"},
        {L"%u%% Bonus to Attack Rating", L"+%u%% Attack Rating"},
        {L"%u%% Life Stolen per Hit", L"%u%% Life Steal"},
        {L"%u%% Mana Stolen per Hit", L"%u%% Mana Steal"},
    };
    static_assert(sizeof(labels) / sizeof(labels[0]) == kEffects.size());
    constexpr wchar_t heading[] = L"\u00ffc8Based on run depth\u00ffc0\n";
    constexpr std::size_t start = sizeof(heading) / sizeof(wchar_t) - 1;
    if (!capacity) return false;
    *out = 0;
    if (capacity <= start) return false;
    std::wmemcpy(out, heading, start);
    for (bool compact : {false, true}) {
        std::size_t used = start;
        std::size_t i = 0;
        for (; i < active.size(); ++i) {
            if (!active[i]) continue;
            const auto format = compact ? labels[i].shortForm : labels[i].full;
            const int n = std::swprintf(out + used, capacity - used, format,
                Bonus(kEffects[i], 1, depth));
            if (n < 0 || static_cast<std::size_t>(n) + 2 > capacity - used) break;
            used += n;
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
