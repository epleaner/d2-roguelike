#pragma once

#include <array>
#include <cstddef>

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
};

// Slot numbers match the engine's BodyLocation values. New effects also need
// an authenticated, statless TXT affix row and a verified native stat.
constexpr unsigned kJewelryAndBoots =
    (1u << 2) | (1u << 6) | (1u << 7) | (1u << 9);
inline constexpr std::array<Effect, 2> kEffects{{
    {AffixSide::Suffix, 748, 80, 1, 99, kJewelryAndBoots,
        L"+1% Better Chance of Getting Magic Items per Run Depth", 1u, 324u},
    {AffixSide::Prefix, 1713, 85, 1, 99, kJewelryAndBoots,
        L"+1% Experience Gained per Run Depth", 2u, 90u},
}};

// Each independent item-stat bank uses signature 16 and four effect bits.
// Older charms may carry both effects in stat 324; the previous unique cm1
// used the separate banks and remains readable after the base changes to cm2.
constexpr unsigned kCharmSignature = 16u;
constexpr unsigned kCharmCapacityMask = 15u;
constexpr unsigned kLegacyCharmStatId = 324u;
constexpr unsigned kLegacyCharmBits = 3u;
constexpr unsigned RegisteredCharmBits(unsigned statId) {
    unsigned bits = 0;
    for (const Effect& effect : kEffects)
        if (effect.charmStatId == statId) bits |= effect.charmBit;
    return bits;
}
constexpr unsigned DecodeMask(unsigned value, unsigned allowedBits) {
    if (value <= kCharmSignature || value > kCharmSignature + kCharmCapacityMask)
        return 0u;
    const unsigned bits = value - kCharmSignature;
    return (bits & ~allowedBits) ? 0u : bits;
}
constexpr unsigned BankMask(unsigned statId, unsigned value) {
    return DecodeMask(value, RegisteredCharmBits(statId));
}
constexpr unsigned LegacyCharmMask(unsigned value) {
    return DecodeMask(value, kLegacyCharmBits);
}
// UniqueItems.txt index is the linker key; patchstring localizes this exact
// cm2 unique as Tome of Rememberance.
constexpr char kTomeUniqueKey[] = "d2lab_unique_1_name";
constexpr bool TomeIdentity(unsigned quality, const char* code,
    const char* uniqueKey) {
    if (quality != 7 || !code || !uniqueKey ||
        code[0] != 'c' || code[1] != 'm' || code[2] != '2' ||
        (code[3] != ' ' && code[3] != '\0')) return false;
    for (unsigned i = 0; i < sizeof(kTomeUniqueKey); ++i)
        if (uniqueKey[i] != kTomeUniqueKey[i]) return false;
    return true;
}
constexpr bool PreviousTomeIdentity(unsigned quality, const char* code,
    const char* uniqueKey) {
    if (quality != 7 || !code || !uniqueKey ||
        code[0] != 'c' || code[1] != 'm' || code[2] != '1' ||
        (code[3] != ' ' && code[3] != '\0')) return false;
    for (unsigned i = 0; i < sizeof(kTomeUniqueKey); ++i)
        if (uniqueKey[i] != kTomeUniqueKey[i]) return false;
    return true;
}
constexpr bool CharmCode(const char* code) {
    return code && code[0] == 'c' && code[1] == 'm' &&
        code[2] >= '1' && code[2] <= '3' &&
        (code[3] == ' ' || code[3] == '\0');
}

template <std::size_t N>
constexpr bool Valid(const std::array<Effect, N>& effects) {
    for (std::size_t i = 0; i < N; ++i) {
        const Effect& effect = effects[i];
        if (!effect.affixId || effect.affixId > 65535 || effect.statId > 511 ||
            !effect.perDepth || effect.perDepth > 1024 || !effect.maxDepth ||
            effect.maxDepth > 99 || !effect.equipmentSlots ||
            (effect.equipmentSlots & ~0x1ffeu) || !effect.tooltip || !*effect.tooltip ||
            !effect.charmStatId || effect.charmStatId >= 511 ||
            !effect.charmBit || (effect.charmBit & (effect.charmBit - 1u)) ||
            (effect.charmBit & ~kCharmCapacityMask))
            return false;
        for (std::size_t j = 0; j < i; ++j)
            if (effects[j].statId == effect.statId ||
                (effects[j].charmStatId == effect.charmStatId &&
                 effects[j].charmBit == effect.charmBit) ||
                (effects[j].side == effect.side && effects[j].affixId == effect.affixId))
                return false;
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
    return count * effect.perDepth * (depth < effect.maxDepth ? depth : effect.maxDepth);
}
}
